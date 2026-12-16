#include "menu_dungeon.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <memory>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "app/gameloop.hpp"
#include "battlemenu.hpp"
#include "btactstatus.hpp"
#include "btitem.hpp"
#include "btmisc.hpp"
#include "camera.hpp"
#include "clsmes.hpp"
#include "dataalloc.hpp"
#include "dataread.hpp"
#include "debugfont.hpp"
#include "dun/gameloop.hpp"
#include "dungeon/limits.hpp"
#include "editatra.hpp"
#include "gamepad.hpp"
#include "item/host.hpp"
#include "itemdata.hpp"
#include "localize/localize.hpp"
#include "mainitemmodel.hpp"
#include "mainselect.hpp"
#include "mds.hpp"
#include "memcard.hpp"
#include "memorycardaccess.hpp"
#include "menu_inventory.hpp"
#include "menu_misc.hpp"
#include "menu_tree.hpp"
#include "menuetc.hpp"
#include "menuitemstep.hpp"
#include "mglib.hpp"
#include "nowload.hpp"
#include "platform/input.hpp"
#include "platform/load_work_profile.hpp"
#include "rect.hpp"
#include "savedata.hpp"
#include "shot_freefuncs.hpp"
#include "snd.hpp"
#include "texture.hpp"
#include "ui/dungeon_plates.hpp"
#include "ui/framework.hpp"
#include "ui/menu_pointer.hpp"
#include "userstatus.hpp"
#include "weaponelement.hpp"

namespace dc::game {

using namespace dc::localize;

namespace {

/**
 * Steps of the character change menu, as CHARA_CHANGE_MENU::step holds them.
 */
// clang-format off
enum class CharaChangeStep : s8 {
    Select     = 0, /**< Choosing a party member on the ring. */
    Turning    = 1, /**< Turning the ring toward the newly selected member. */
    ItemPrompt = 2, /**< Asking whether to use Stand-in Powder. */
    Blocked    = 3, /**< Showing why the leader cannot change. */
    Unk4       = 4, /**< Handled as Blocked; never entered. */
    Loading    = 5, /**< Loading the new leader. */
    Loaded     = 6, /**< Finishing the new leader's load. */
    Unk7       = 7, /**< Counting down before closing; never entered. */
};

// clang-format on

/**
 * State of the character change menu and its character positions.
 */
struct CHARA_CHANGE_MENU {
    s8              selected;       /**< Party member the ring has turned to. */
    s8              cursor_row;     /**< Row the cursor is on in the message window. */
    s8              party_size;     /**< Number of party members on the ring. */
    CharaChangeStep step;           /**< Step of the menu's state machine. */
    float           turn_frame;     /**< Frames the ring has spent turning toward the newly selected member. */
    float           ring_pos[6][2]; /**< Each member's offset from the ring's centre. */
    s16             ring_slot[6];   /**< Each member's place on the ring, counted from the front. */
    float           turn_direction; /**< Direction the ring turns: 1 after selecting the previous member, -1 after the next. */
    s16             reset_on_open;  /**< Cleared when the menu opens; nothing reads it. */
    u8              unk_4a[2];
    s32             unk_4c; /**< Frames spent in the closing and fade steps. */
    u8              unk_50[2];
    s8              change_blocked; /**< Why the leader cannot change: 0 free, 1 in a restricted zone, 2 Osmond in a state that forbids it. */
    u8              unk_53;
    float           cursor_x; /**< Screen x of the cursor. */
    float           cursor_y; /**< Screen y of the cursor. */
    s16             mode;     /**< Mode the menu was opened with; 1 uses up an item when the leader changes. */
    u8              unk_5e[2];
};

STATIC_ASSERT(sizeof(CHARA_CHANGE_MENU) == 0x60);

/**
 * State of the debug item menu, which hands out any item on request.
 */
struct ITEM_AUTO_GET {
    s32 selection;  /**< Entry the cursor stands on. */
    s32 page;       /**< Page of 64 entries the cursor is on. */
    s32 show_model; /**< Toggled by the key that previews the selected item's model. */
};

STATIC_ASSERT(sizeof(ITEM_AUTO_GET) == 0xC);

CHARA_CHANGE_MENU ChangeMenu;

/**
 * The select's own messages (dunlog.bin), and the message its window shows and that message's insert.
 */
short *g_floor_messages = nullptr;
int    g_window_message = 10;
int    g_window_insert = -1;

/** Number of floors available in each dungeon. */
constexpr std::array<int, 7> maxFloorTbl__4 = {15, 17, 18, 18, 15, 25, 100};

int  DunEnterMenuKey();
void DunEnterDraw();
void DrawDunEnterBack(int alpha);
void DrawItemDataView(int item_no);

/**
 * Adds one attachment's values into another, scaled by a factor.
 */
void PlusAttachmentVolume(ATTACH_LIST *base, ATTACH_LIST *add, float scale) {
    for (int i = 0; i < 4; i++) {
        base->status[i] += add->status[i] * scale;
    }

    for (int i = 0; i < 5; i++) {
        base->elem[i] += add->elem[i] * scale;
    }

    for (int i = 0; i < 10; i++) {
        base->vs_monster[i] += add->vs_monster[i] * scale;
    }
}

} // namespace

DUN_ENTER_MENU DEnterMenu;

int MenuEtcErrCnt;

/** Texture of the dungeon entrance board. */
CTexture *DunLogBoard;

CDngStatusData *DEnterStatusPt;

int GetWeaponAttachStatusUp(WEAPON_HAVE *weapon, int stat) {
    if (GetWeaponData(weapon->item_no) == nullptr || weapon->item_no < ITEM_WEAPON_START) {
        return 0;
    }

    int total = 0;

    for (int i = 0; i < 6; i++) {
        if (weapon->attach[i].item_no - ITEM_ATTACH_START < 0) {
            continue;
        }

        int multiplier = 1;

        if (weapon->attach_kind[i] == 3) {
            multiplier = 2;
        }

        ATTACH_LIST *attach = &weapon->attach[i];

        if (stat < 5) {
            total += attach->status[stat - 1] * multiplier;
        } else if (stat >= 8 && stat < 0xD) {
            total += attach->elem[stat - 8] * multiplier;
        } else {
            total += attach->vs_monster[stat - 14] * multiplier;
        }
    }

    return total;
}

void SetWeaponAttachStatus(WEAPON_HAVE *result) {
    if (result == nullptr) {
        return;
    }

    CDngStatusData *dng_status = SaveData->GetDngStatus();

    if (dng_status == nullptr) {
        std::println("cdng is NULL!!!!");
        return;
    }

    const int    chara = dng_status->cur_chara;
    WEAPON_HAVE *equipped = EquippedWeapon(*dng_status, chara);
    if (equipped == nullptr) {
        // A character a floor called before they joined (the debug floor select) fights with their starting weapon, as they'd hold on
        // joining (HeldWeaponNo), where the slot before theirs would have lent its weapon's values.
        WEAPON_HAVE starting{};
        WepDataListToHaveCopy(HeldWeaponNo(*dng_status, chara), &starting);
        WeaponAllValueSet(&starting, result, 0);
        return;
    }
    WeaponAllValueSet(equipped, result, 0);
}

void WeaponAllValueSet(WEAPON_HAVE *weapon, WEAPON_HAVE *result, int full) {
    WEAPON_DATA *data = GetWeaponData(weapon->item_no);

    if (data == nullptr) {
        return;
    }

    ATTACH_LIST *attaches = weapon->attach;
    ATTACH_LIST  total{};
    float        rate = GetNowWeaponRate(weapon);

    if (full) {
        rate = 1.0f;
    }

    int flags = weapon->flags;
    std::memcpy(result, weapon, sizeof(WEAPON_HAVE));

    for (int i = 0; i < GetWeaponHoleNum(weapon->item_no); i++) {
        if (data->hole[i] <= 0) {
            break;
        }

        float scale = 1.0f;

        if (weapon->attach_kind[i] == 3) {
            scale = 2.0f;
        }

        PlusAttachmentVolume(&total, &attaches[i], scale);

        flags |= AttachmentAbilities(attaches[i]);
    }

    result->flags = CheckWeaponOptionStatus(flags);
    int limit[4] = {data->attack_max, 99, 99, data->magic_max};
    limit[0] *= rate;
    limit[3] *= rate;
    int value = result->attack + total.status[0];
    value *= rate;

    if (limit[0] < value) {
        result->attack = limit[0];
    } else {
        result->attack = value;
    }

    value = result->endurance + total.status[1];
    value *= rate;

    if (limit[1] < value) {
        result->endurance = limit[1];
    } else {
        result->endurance = value;
    }

    value = result->speed + total.status[2];
    value *= rate;

    if (value >= limit[2]) {
        result->speed = limit[2];
    } else {
        result->speed = value;
    }

    value = result->magic + total.status[3];
    value *= rate;

    if (limit[3] < value) {
        result->magic = limit[3];
    } else {
        result->magic = value;
    }

    for (int i = 0; i < 5; i++) {
        value = result->elem[i] + total.elem[i];
        value *= rate;

        if (value >= 99) {
            result->elem[i] = 99;
        } else {
            result->elem[i] = value;
        }
    }

    for (int i = 0; i < 10; i++) {
        value = result->vs_monster[i] + total.vs_monster[i];
        value *= rate;

        if (value >= 99) {
            result->vs_monster[i] = 99;
        } else {
            result->vs_monster[i] = value;
        }
    }
}

// The slot is caller supplied: bad attachment IDs and slot indices are rejected before looking up
// data or forming a pointer into the inventory.
int SetAttachMentValue(int item_no, int slot, short level, ATTACH_LIST * /*unused*/) {
    if (slot < 0 || slot >= 43 || GetAttachData(item_no) == nullptr) {
        return -1;
    }

    if (SaveData == nullptr) {
        return -1;
    }

    CDngStatusData *status = SaveData->GetDngStatus();
    if (status == nullptr) {
        return -1;
    }

    DNG_CONSUMABLE *items = status->consumable_items;
    auto           *attach = reinterpret_cast<ATTACH_LIST *>(&items[slot]);
    s16             held_no = attach->item_no;
    if (GetAttachData(held_no) == nullptr) {
        return -1;
    }

    ATTACH_DATA *data = GetAttachData(item_no);
    std::memset(attach, 0, sizeof(*attach));
    std::memcpy(attach, data, sizeof(*attach));

    if (level <= 0) {
        level = 1;
    } else if (level > 3) {
        level = 3;
    }

    if (item::AttachmentRoll(held_no) >= 0) {
        attach->status[item::AttachmentRoll(held_no)] += level;
    }

    return 0;
}

int AttachmentAbilities(const ATTACH_LIST &attach) {
    // A sphere's carried abilities, and a custom attachment's own; 0 and 1 mean none, as retail's spheres have it.
    const bool carries = attach.item_no == ITEM_ATTACH_SYNTHESIS_SPHERE || (attach.item_no >= item::kCustomFirst && item::KindOf(attach.item_no) == item::Kind::Attachment);
    return carries && attach.sphere_flags != 0 && attach.sphere_flags != 1 ? attach.sphere_flags : 0;
}

int GetAttachVolumeForMsg(ATTACH_LIST *attach) {
    if (attach == nullptr || GetAttachData(attach->item_no) == nullptr) {
        return 0;
    }

    if (item::AttachmentRoll(attach->item_no) >= 0) {
        return attach->status[item::AttachmentRoll(attach->item_no)];
    }

    if (attach->item_no == ITEM_ATTACH_SYNTHESIS_SPHERE) {
        return attach->sphere_level;
    }

    return 0;
}

int InitDunEnterMenu(int texture_block, int dungeon, int requested_floor) {
    SaveData->QuestDungeon(dungeon, 1);
    DEnterStatusPt = reinterpret_cast<CDngStatusData *>(UserStatus);
    StartReadBG();
    u_long128 *buffer = MenuCalcBufAlignment(reinterpret_cast<u_long128 *>(read_buffer));
    DEnterMenu.dungeon = dungeon;
    std::array<char, 108> language_dir{};
    GetPathReadDifferntLang(language_dir.data());
    std::string path = std::format("{}dunenter/dunenter{}.pak", language_dir.data(), static_cast<int>(DEnterMenu.dungeon));
    int         size = 0;
    LoadFileBG(path.data(), buffer, &size);
    ReadBG();
    MenuEtcErrCnt = 0;
    DEnterMenu.texture_block = texture_block;
    DEnterMenu.textures_ready = 0;
    DEnterMenu.loading = true;
    DEnterMenu.counter = 0;
    DEnterMenu.state = DUN_ENTER_FADE_IN;
    DEnterMenu.requested_floor = requested_floor;

    if (requested_floor >= 0) {
        DEnterMenu.state = DUN_ENTER_DIRECT;
        return 1;
    }

    int first_open = -1;
    int floor = DEnterStatusPt->floor_reached[dungeon];

    if (dungeon == 5) {
        if (floor >= maxFloorTbl__4[dungeon]) {
            floor = maxFloorTbl__4[dungeon] - 1;
        }

        std::println("maxfloor = {}", floor);
    }

    if (floor >= 0) {
        DEnterMenu.floor_count = floor + 1;
    } else {
        DEnterMenu.floor_count = 1;
    }

    for (floor = 0; floor < maxFloorTbl__4[dungeon]; floor++) {
        DEnterMenu.max_atra[floor] = DEnterStatusPt->GetMaxAtraNum(dungeon, floor);
        DEnterMenu.collected_atra[floor] = DEnterStatusPt->GetAtraNum(dungeon, floor);
        DEnterMenu.kills[floor] = DEnterStatusPt->ChkKills(dungeon, floor);

        if (DEnterMenu.kills[floor] > 999) {
            DEnterMenu.kills[floor] = 999;
        }

        if (first_open == -1 && static_cast<u8>(DEnterMenu.max_atra[floor]) != static_cast<u8>(DEnterMenu.collected_atra[floor])) {
            first_open = floor;
        }
    }

    DEnterMenu.selected_floor = DEnterMenu.floor_count - 1;
    DEnterMenu.scroll_top = DEnterMenu.selected_floor;

    if (first_open > -1) {
        DEnterMenu.selected_floor = first_open;
        DEnterMenu.scroll_top = DEnterMenu.selected_floor;
    }

    if (DEnterMenu.scroll_top > DEnterMenu.floor_count - 5) {
        DEnterMenu.scroll_top = DEnterMenu.floor_count - 5;

        if (DEnterMenu.scroll_top < 0) {
            DEnterMenu.scroll_top = 0;
        }
    }

    std::println("DEnterMenu.select = {}", static_cast<int>(DEnterMenu.selected_floor));
    std::println("DEnterMenu.topline = {}", static_cast<int>(DEnterMenu.scroll_top));
    DEnterMenu.list_y = 118.0f - 40.0f * DEnterMenu.scroll_top;
    s8 lines = DEnterMenu.floor_count;

    if (lines < 5) {
        lines = 5;
    }

    DEnterMenu.scroll_bar_y = 122.0f + 108.0f * DEnterMenu.scroll_top / lines;
    GamePad.SetAutoRepeat(PAD_L2 | PAD_R2 | PAD_L1 | PAD_R1 | PAD_DPAD, 30, 5);
    GamePad.MenuModeOn(0x78);
    return 1;
}

namespace {

/**
 * Restores the pad and textures when the dungeon entrance menu closes.
 */
void ExitDunEnterMenu() {
    GamePad.AutoRepeatOff();
    GamePad.MenuModeOff();
    MenuTextureReload(DEnterMenu.texture_block);
    DngActiveItemTextureCopy();
    DngActiveWeaponTextureCopy();
    TexManager.DeleteTextureBlock(DEnterMenu.texture_block);
}

} // namespace

int DunEnterMenuLoop() {
    rand();
    ReadBG();
    int result = DunEnterMenuKey();
    DunEnterDraw();
    ItemVolumeStep.LoopStep(60);

    if (0 <= result) {
        ExitDunEnterMenu();
        ItemVolumeStep.CheckItemVolume();
        result = DEnterMenu.result;
    }

    return result;
}

namespace {

/**
 * Leaving the dungeon from its floor select, which retail has no way to do: Circle asks, and Yes fades
 * out and leaves for the dungeon's town as leaving the dungeon does (dun/gameloop.cpp).
 */
struct LeaveQuestion {
    bool open = false;
    int  choice = 1;     /**< 0 Yes, 1 No. */
    bool chosen = false; /**< Yes was chosen: it stays lit while the select fades out. */
    int  chosen_frames = 0;
} g_leave;

ui::Cursor g_leave_cursor;

// The question's Yes stays lit as long as the battle menu's answers do (move_menu.cpp).
constexpr int kLeaveLitFrames = 9;

std::string LeaveTitle() {
    return LocalizeText("dungeon.floor_select.leave", "Leave dungeon?");
}

void OpenLeaveQuestion() {
    g_leave = {.open = true, .choice = 1};
    const ui::Rect no = ui::ConfirmModal::ButtonRect(LeaveTitle(), "", 1);
    g_leave_cursor.SnapTo(static_cast<float>(no.x - 34), static_cast<float>(no.y + 3));
    ComMenuSePlay(MENU_SOUND_CONFIRM);
}

void LeaveQuestionKey() {
    if (GamePad.Down(PAD_UP | PAD_DOWN)) {
        g_leave.choice ^= 1;
        ComMenuSePlay(MENU_SOUND_CURSOR);
    }
    if (GamePad.Down(PAD_CROSS)) {
        g_leave.open = false;
        if (g_leave.choice == 0) {
            g_leave.chosen = true;
            DEnterMenu.result = kDunEnterLeave;
            DEnterMenu.state = DUN_ENTER_FADE_OUT;
            ComMenuSePlay(MENU_SOUND_CONFIRM);
        } else {
            ComMenuSePlay(MENU_SOUND_REFUSE);
        }
    } else if (GamePad.Down(PAD_CIRCLE)) {
        g_leave.open = false;
        ComMenuSePlay(MENU_SOUND_REFUSE);
    }
}

int DunEnterMenuKey() {
    int result = -1;

    switch (DEnterMenu.state) {
        case DUN_ENTER_FADE_IN:
        case DUN_ENTER_DIRECT:
            if (DEnterMenu.textures_ready == 0 && ReadBGSync() == 0) {
                LOADTEXTURE_INFO2 textures[] = {
                    {const_cast<char *>("#frame_menu_enter#640#" SCREEN_HEIGHT_STR "#4"), DEnterMenu.texture_block, 0},
                    {nullptr,                                                             DEnterMenu.texture_block, 0},
                    {nullptr,                                                             0,                        0},
                };
                BG_READ_INFO *archive = GetReadBGFile(0);
                textures[1].name = reinterpret_cast<char *>(GetPackFile(reinterpret_cast<u_int *>(archive->buffer), const_cast<char *>("dunenter.img"), nullptr));
                TexManager.DeleteTextureBlock(DEnterMenu.texture_block);
                TexManager.CleanUpTextureList();
                TexManager.LoadTextureBlockEX(-1, textures);
                DunLogBoard = TexManager.GetTexture("dunenter", DEnterMenu.texture_block);
                InitMenuMesSet(MENU_MES_SET_DUNGEON_ENTER, reinterpret_cast<short *>(GetPackFile(reinterpret_cast<u_int *>(archive->buffer), const_cast<char *>("dunlog.bin"), nullptr)));
                CommonMenuMes2.mes_made = -1;
                CommonMenuMes2.MakeMesWin(10);
                g_floor_messages = CommonMenuMes2.buff;
                g_window_message = 10;
                g_window_insert = -1;
                g_leave = {};
                DEnterMenu.textures_ready = 1;
                DEnterMenu.loading = false;
                std::println("tex enter end ");
            } else {
                MenuEtcErrCnt++;
            }

            if (DEnterMenu.textures_ready != 0) {
                DEnterMenu.counter++;
            }

            if (DEnterMenu.textures_ready != 0 && DEnterMenu.counter > 30) {
                DEnterMenu.state = DUN_ENTER_SELECT;
                DEnterMenu.counter = 0;

                if (DEnterMenu.requested_floor >= 0) {
                    DEnterMenu.state = DUN_ENTER_FADE_OUT;
                    DEnterMenu.result = DEnterMenu.requested_floor;
                    result = 1;
                }
            }

            break;
        case DUN_ENTER_FADE_OUT:
            DEnterMenu.counter++;

            if (DEnterMenu.counter > 46) {
                result = 1;
            }

            break;
        case DUN_ENTER_SELECT: {
            if (g_leave.open) {
                LeaveQuestionKey();
                break;
            }

            const int selected = DEnterMenu.selected_floor;
            const int scroll_top = DEnterMenu.scroll_top;

            if (GamePad.Down(PAD_UP)) {
                DEnterMenu.selected_floor--;

                if (DEnterMenu.selected_floor < DEnterMenu.scroll_top) {
                    DEnterMenu.scroll_top--;
                }
            } else if (GamePad.Down(PAD_DOWN)) {
                DEnterMenu.selected_floor++;

                if (DEnterMenu.scroll_top + 4 < DEnterMenu.selected_floor) {
                    DEnterMenu.scroll_top++;
                }
            } else if (GamePad.Down(PAD_R2 | PAD_R1 | PAD_RIGHT)) {
                DEnterMenu.scroll_top += 5;
                DEnterMenu.selected_floor += 5;
            } else if (GamePad.Down(PAD_L2 | PAD_L1 | PAD_LEFT)) {
                DEnterMenu.scroll_top -= 5;
                DEnterMenu.selected_floor -= 5;
            }

            if (DEnterMenu.scroll_top < 0 || DEnterMenu.selected_floor < 0) {
                DEnterMenu.selected_floor = 0;
                DEnterMenu.scroll_top = 0;
            }

            if (DEnterMenu.floor_count - 1 < DEnterMenu.selected_floor) {
                DEnterMenu.selected_floor = DEnterMenu.floor_count - 1;
                DEnterMenu.scroll_top = DEnterMenu.selected_floor - 4;

                if (DEnterMenu.scroll_top < 0) {
                    DEnterMenu.scroll_top = 0;
                }
            }

            if (DebugMode) {
                if (GamePad.Down2(PAD_R1)) {
                    int max_floor = maxFloorTbl__4[DEnterMenu.dungeon];
                    DEnterMenu.floor_count = max_floor;

                    for (int floor = 0; floor < DEnterMenu.floor_count; floor++) {
                        DEnterMenu.max_atra[floor] = DEnterStatusPt->GetMaxAtraNum(DEnterMenu.dungeon, floor);
                        DEnterMenu.collected_atra[floor] = DEnterStatusPt->GetAtraNum(DEnterMenu.dungeon, floor);
                    }

                    ComMenuSePlay(MENU_SOUND_CONFIRM);
                }

                if (GamePad.On2(PAD_CROSS) && DEnterMenu.kills[DEnterMenu.selected_floor] < 999) {
                    DEnterMenu.kills[DEnterMenu.selected_floor]++;
                }

                if (GamePad.On2(PAD_CIRCLE) && 0 < DEnterMenu.kills[DEnterMenu.selected_floor]) {
                    DEnterMenu.kills[DEnterMenu.selected_floor]--;
                }
            }

            if (DEnterMenu.selected_floor > DEnterMenu.floor_count - 1) {
                DEnterMenu.selected_floor = DEnterMenu.floor_count - 1;
            }

            const int count = DEnterMenu.floor_count;

            if (count > 5) {
                if (DEnterMenu.scroll_top > count - 5) {
                    DEnterMenu.scroll_top = count - 5;

                    if (DEnterMenu.scroll_top < 0) {
                        DEnterMenu.scroll_top = 0;
                        DEnterMenu.selected_floor = 0;
                    }
                }
            } else if (DEnterMenu.selected_floor > count - 1 || DEnterMenu.scroll_top > count - 1) {
                DEnterMenu.selected_floor = count - 1;
                DEnterMenu.scroll_top = 0;
            }

            if (DEnterMenu.scroll_top < 0 || DEnterMenu.selected_floor < 0) {
                DEnterMenu.scroll_top = 0;
                DEnterMenu.selected_floor = 0;
            }

            if (std::abs(DEnterMenu.scroll_top - scroll_top) > 4) {
                DEnterMenu.list_y = 118.0f - 40.0f * DEnterMenu.scroll_top;
                DEnterMenu.scroll_bar_y = 122.0f + 108.0f * DEnterMenu.scroll_top / DEnterMenu.floor_count;
            }

            if (selected != DEnterMenu.selected_floor || scroll_top != DEnterMenu.scroll_top) {
                ComMenuSePlay(MENU_SOUND_CURSOR);
            }

            if (GamePad.Down(PAD_CROSS)) {
                DEnterMenu.result = DEnterMenu.selected_floor;
                DEnterMenu.state = DUN_ENTER_FADE_OUT;
                ComMenuSePlay(MENU_SOUND_CONFIRM);
            } else if (GamePad.Down(PAD_CIRCLE)) {
                // Retail only refuses here.
                OpenLeaveQuestion();
            }

            break;
        }
        default:
            break;
    }

    return result;
}

/**
 * The floor select's hand, and its mouse (FloorSelectPointerUpdate).
 */
ui::MenuHand    g_floor_hand;
ui::MenuPointer g_floor_pointer;
bool            g_floor_select_active = false;

// How tall the floor list's rows are, the first in view at the list's eased height.
constexpr int kRowStride = 0x28;

/**
 * The limit the open dungeon's floor puts on the party (dungeon/limits.hpp).
 */
int FloorLimitAt(int floor) {
    if (DEnterMenu.dungeon >= 6 || floor < 0 || floor >= DEnterMenu.floor_count) {
        return RES_LIMIT_ZONE_NONE;
    }
    return dungeon::FloorLimit(*DEnterStatusPt, DEnterMenu.dungeon, floor);
}

// The floor select's board (game:floor_select): where its list is cut, and what of it the code works out.
ui::node::GameScreen &FloorSelectScreen() {
    static ui::node::GameScreen screen("game:floor_select");
    return screen;
}

// The rows of the screen the list shows between, from its place on it.
struct FloorListRows {
    int top = 0;
    int bottom = 0;
};
FloorListRows ListRows() {
    const ui::node::Rect2 list = FloorSelectScreen().PlaceOf("floor_select/list");
    return {static_cast<int>(list.y), static_cast<int>(list.Bottom())};
}

ui::node::Vec2 Shift(int x, int y) { return {static_cast<float>(x), static_cast<float>(y)}; }

// The values of a floor's row at `under`, its top at row_y on the screen: the dungeon's name for a floor, its number, and either what its last is called
// or the Atla left on it and found.
void SetFloorRow(ui::node::ScreenValues &values, const std::string &under, int floor, int row_y, int alpha, const FloorListRows &list) {
    const int            dungeon = DEnterMenu.dungeon;
    const ui::node::Vec2 cut = Shift(list.top, list.bottom);
    const auto           set_marks = [&](std::string_view of, int count) {
        values.Set(std::format("{}{}", under, of), static_cast<double>(count));
        for (int mark = 0; mark < count; mark++) {
            // Cut ten rows over the list's top, as retail cuts them.
            values.Set(std::format("{}{}.{}.cut", under, of, mark), Shift(list.top - 10, list.bottom));
        }
    };

    values.Set(under + "is_open", floor < DEnterMenu.floor_count);
    if (floor >= DEnterMenu.floor_count) {
        return;
    }
    values.Set(under + "alpha", static_cast<double>(MenuAlpha(alpha)));

    // The name, and the number after it, further right the wider the language's name is and the fewer digits it has.
    const int name_y = row_y + 4;
    const int source = (dungeon >= 6 ? dungeon - 6 : dungeon) * 32;
    values.Set(under + "has_name", name_y < list.bottom && name_y + 0x1C >= list.top);
    values.Set(under + "name_region", ui::node::Rect2{dungeon >= 6 ? 128.0f : 0.0f, static_cast<float>(source), 112.0f, 28.0f});

    const int number = dungeon == 5 ? BtGetFloorLevel(floor) : floor + 1;
    int       offset = number < 10 ? -6 : 0;
    if (dungeon == 5 || dungeon == 6) {
        offset = number < 10 ? -12 : number < 100 ? -6 : dungeon == 6 && GetMenuLangFlag() > LANG_JAPANESE ? 8 : 0;
    }
    constexpr std::array<std::array<int, 7>, 7> name_width = {{
        {0x50, 0x6E, 0x48, 0x68, 0x38, 0x30, 0x50},
        {0x52, 0x68, 0x60, 0x60, 0x38, 0x30, 0x64},
        {0x52, 0x68, 0x60, 0x60, 0x38, 0x30, 0x64},
        {0x52, 0x68, 0x60, 0x62, 0x38, 0x30, 0x66},
        {0x5C, 0x68, 0x60, 0x60, 0x2E, 0x30, 0x64},
        {0x52, 0x68, 0x60, 0x60, 0x38, 0x30, 0x64},
        {0x52, 0x68, 0x60, 0x60, 0x38, 0x50, 0x64},
    }};
    // Shown while what's left of the name, its cut height counted from its uncut top, reaches the list.
    const int height = ui::ClippedRows::Clip(name_y, source, 0x1C, list.top, list.bottom).height;
    values.Set(under + "has_number", name_y < list.bottom && name_y + height >= list.top);
    values.Set(under + "number", static_cast<double>(number));
    values.Set(under + "number_end", Shift(0x20 + offset + name_width[static_cast<std::size_t>(GetMenuLangFlag())][static_cast<std::size_t>(dungeon)], 4));

    const bool last = floor == maxFloorTbl__4[static_cast<std::size_t>(dungeon)] - 1;
    values.Set(under + "is_last", last && row_y + 6 < list.bottom);
    values.Set(under + "dungeon", static_cast<double>(dungeon));
    values.Set(under + "cut", cut);

    const int collected = last || dungeon >= 6 ? 0 : static_cast<u8>(DEnterMenu.collected_atra[floor]);
    const int remaining = last || dungeon >= 6 ? 0 : std::max(static_cast<u8>(DEnterMenu.max_atra[floor]) - collected, 0);
    set_marks("left", remaining);
    set_marks("found", collected);
    values.Set(under + "found_from", Shift(0x72 + 0x20 + remaining * 0x1A, 0));
}

// The values of a floor's counts at `under`, their top at y on the screen: the Atla found on it of all there are, and the enemies beaten there.
bool SetFloorCounts(ui::node::ScreenValues &values, const std::string &under, int floor, int y, int alpha, const FloorListRows &list) {
    if (!(list.top < y + 0x24) || list.bottom <= y) {
        return false;
    }
    values.Set(under + "alpha", static_cast<double>(MenuAlpha(alpha)));
    values.Set(under + "cut", Shift(list.top, list.bottom));
    values.Set(under + "has_found", list.top < y + 8 && y + 8 < list.bottom);
    values.Set(under + "found", static_cast<double>(static_cast<u8>(DEnterMenu.collected_atra[floor])));
    values.Set(under + "has_all", y + 0x10 < list.bottom);
    values.Set(under + "all", static_cast<double>(static_cast<u8>(DEnterMenu.max_atra[floor])));
    values.Set(under + "has_skull", y + 1 < list.bottom);

    // The digits of the enemies beaten, the ones first, cut a little over the list's foot. Retail draws each a row shorter than its picture.
    int       number = DEnterMenu.kills[floor];
    const int bottom = list.bottom - 6;
    const int digits = y + 0x10 < list.bottom - 4 ? GetNumberKeta(number) : 0;
    values.Set(under + "kills", static_cast<double>(digits));
    for (int i = 0; i < digits; i++, number /= 10) {
        const std::string     digit = std::format("{}kills.{}.", under, i);
        const ui::ClippedRows rows = ui::ClippedRows::Clip(y + 0x10, 0x48, 12, list.top, bottom);
        values.Set(digit + "is_shown", rows.y < bottom && rows.height > 1);
        values.Set(digit + "digit", ui::node::Rect2{0.0f, static_cast<float>(rows.y - y), 12.0f, static_cast<float>(rows.height - 1)});
        values.Set(digit + "cell", ui::node::Rect2{static_cast<float>((number % 10) * 12 + 0x20), static_cast<float>(rows.source), 12.0f, static_cast<float>(rows.height)});
    }
    return true;
}

// The values of the board, easing its list and its bar a tick towards the first floor in view.
void SetFloorBoard(ui::node::ScreenValues &values, int alpha) {
    const ui::node::Rect2 board = FloorSelectScreen().PlaceOf("floor_select/board");
    const int             y = static_cast<int>(board.y);
    const FloorListRows   list = ListRows();
    const int             target = y + 0x1C - DEnterMenu.scroll_top * kRowStride;
    const int             step = static_cast<int>(static_cast<float>(target) - DEnterMenu.list_y);
    DEnterMenu.list_y += step >> 2;

    if (std::abs(step) < 2) {
        DEnterMenu.list_y = target;
    }

    const double dim = MenuAlpha((alpha * 80) >> 7);
    values.Set("alpha", static_cast<double>(MenuAlpha(alpha)));
    values.Set("dim", dim);
    values.Set("is_at_top", DEnterMenu.scroll_top == 0);

    const int first_y = static_cast<int>(DEnterMenu.list_y);
    int       rows = 0;
    for (int floor = 0; floor < 100 && first_y + floor * kRowStride < list.bottom; floor++) {
        const int row_y = first_y + floor * kRowStride;
        if (row_y + kRowStride <= list.top) {
            continue;
        }
        const std::string under = std::format("rows.{}.", rows++);
        values.Set(under + "place", Shift(0, row_y - y));
        values.Set(under + "dim", dim);
        values.Set(under + "cut", Shift(list.top, list.bottom));
        SetFloorRow(values, under, floor, row_y, alpha, list);
    }
    values.Set("rows", static_cast<double>(rows));

    int counts = 0;
    for (int floor = 0; floor < std::min<int>(DEnterMenu.floor_count, maxFloorTbl__4[static_cast<std::size_t>(DEnterMenu.dungeon)] - 1); floor++) {
        const int         count_y = first_y - 1 + floor * kRowStride;
        const std::string under = std::format("counts.{}.", counts);
        if (count_y < list.bottom && SetFloorCounts(values, under, floor, count_y, alpha, list)) {
            values.Set(under + "place", Shift(0x16E, count_y - y));
            counts++;
        }
    }
    values.Set("counts", static_cast<double>(counts));

    // The scroll bar eases toward the list's scroll position and shrinks with a longer list.
    const int count = std::max<int>(DEnterMenu.floor_count, 5);
    const int bar_y = static_cast<int>(DEnterMenu.scroll_bar_y += (static_cast<int>(32.0f + y + 108.0f * DEnterMenu.scroll_top / count) - DEnterMenu.scroll_bar_y) / 4.0f);
    const int height = std::min(static_cast<int>(540.0f / count), y + 0x98 - bar_y - 8);
    values.Set("bar", Shift(0x1FC, bar_y - y));
    values.Set("bar.middle", ui::node::Rect2{0.0f, 4.0f, 8.0f, static_cast<float>(std::max(height, 0))});
    values.Set("bar.bottom", Shift(0, 4 + height));

    // The dungeon's name over the board: painted, the Demon Shaft's in two halves, or with its plate blank in the port's lettering.
    const int dungeon = DEnterMenu.dungeon;
    const int icon = std::min(dungeon, 5);
    values.Set("is_shaft", dungeon == 6);
    values.Set("has_plate", dungeon != 6);
    values.Set("plate", ui::node::Rect2{static_cast<float>((icon / 3) << 8), static_cast<float>((icon % 3) * 40 + 0x100), 256.0f, 40.0f});
    values.Set("is_lettered", ui::dungeon_plates::Blank());
    const ui::node::Rect2 title = FloorSelectScreen().PlaceOf("floor_select/board/frame/title");
    values.Set("name", ui::node::ScreenStep{[=](ui::node::Canvas &, const ui::node::Color &) {
                   MenuTextureReload(0x1A);
                   ui::dungeon_plates::DrawName(dungeon, static_cast<int>(title.x), static_cast<int>(title.y), alpha);
                   MenuTextureReload(DEnterMenu.texture_block);
               }});
}

// The values of what chooses a floor: the corners closing in on its row and the hand beside it, at the mouse while it's in use. Steps the corners.
void SetFloorCursor(ui::node::ScreenValues &values) {
    values.Set("is_choosing", DEnterMenu.state == DUN_ENTER_SELECT);
    if (DEnterMenu.state != DUN_ENTER_SELECT) {
        return;
    }
    const ui::node::Rect2 choice = FloorSelectScreen().PlaceOf("floor_select/choice");
    const int             cursor_y = (DEnterMenu.selected_floor - DEnterMenu.scroll_top) * kRowStride + static_cast<int>(choice.y) + 1;
    static int            DunWakuCnt = 0;
    const float           wave = 0.2f * DunWakuCnt;
    const int             left = static_cast<int>(94.0f + wave);
    const int             top = static_cast<int>(cursor_y + wave);
    const int             right = static_cast<int>(204.0f - wave);
    const int             bottom = static_cast<int>((cursor_y + 0x18) - wave);
    values.Set("cursor.top_left", Shift(left, top));
    values.Set("cursor.top_right", Shift(right, top));
    values.Set("cursor.bottom_left", Shift(left, bottom));
    values.Set("cursor.bottom_right", Shift(right, bottom));
    DunWakuCnt++;

    if (DunWakuCnt < 0 || DunWakuCnt >= 30) {
        DunWakuCnt = 0;
    }

    // The hand at the board's side, its shadow three to the right of it and two down.
    const int hand_x = static_cast<int>(FloorSelectScreen().PlaceOf("floor_select/board").x);
    g_floor_hand.SnapTo(static_cast<float>(hand_x), static_cast<float>(cursor_y));
    values.Set("has_hand", !g_leave.open);
    if (float pointer_x = 0.0f, pointer_y = 0.0f; ui::MenuPointerHand(pointer_x, pointer_y)) {
        values.Set("hand.place", Shift(static_cast<int>(pointer_x), static_cast<int>(pointer_y)));
        values.Set("hand.shadow", Shift(static_cast<int>(pointer_x) + 3, static_cast<int>(pointer_y) + 2));
    } else {
        values.Set("hand.place", CursorBob(hand_x, cursor_y));
        values.Set("hand.shadow", CursorBob(hand_x + 3, cursor_y + 2));
    }
}

/**
 * Marks each floor with a limit, while its row is wholly on the board: text cannot be clipped as the
 * rows' pictures are. In Chronicle Sharp, between the row's kill count and the scroll bar (the document's
 * `limit_mark`, for a row at the list's top), in the selection corners' red with the floor digits' outline.
 */
void DrawLimitMarks(int alpha) {
    ui::TextStyle style;
    style.weight = ui::FontWeight::Normal;
    style.align = ui::Alignment::Center;
    style.scale = 1.2f;
    style.drop_shadow = false;
    style.use_custom_rgb = true;
    style.fill_r = 253;
    style.fill_g = 0;
    style.fill_b = 0;
    style.outline_width = 2.0f;
    style.outline_r = 44;
    style.outline_g = 44;
    style.outline_b = 106;
    ui::Label             mark("!", style);
    const FloorListRows   list = ListRows();
    const ui::node::Rect2 place = FloorSelectScreen().PlaceOf("floor_select/limit_mark");

    for (int floor = 0; floor < DEnterMenu.floor_count; floor++) {
        const int row_y = static_cast<int>(DEnterMenu.list_y) + floor * kRowStride;
        if (row_y < list.top || row_y + kRowStride > list.bottom || FloorLimitAt(floor) == RES_LIMIT_ZONE_NONE) {
            continue;
        }
        mark.Draw(static_cast<int>(place.x), row_y + static_cast<int>(place.y) - list.top, alpha);
    }
}

/**
 * Has the window tell the chosen floor's limit in the words the dungeon tells it with on arrival, or
 * ask for a floor as retail's does.
 */
void ShowFloorMessage() {
    int       insert = -1;
    const int limit_message = dungeon::FloorLimitMessage(FloorLimitAt(DEnterMenu.selected_floor), insert);
    const int message = limit_message >= 0 ? limit_message : 10;
    if (message == g_window_message && insert == g_window_insert) {
        return;
    }
    g_window_message = message;
    g_window_insert = insert;
    // Both files number their messages from 0, so the window's laid-out one is forgotten.
    CommonMenuMes2.mes_made = -1;
    if (limit_message >= 0) {
        CommonMenuMes2.buff = DngMes1.buff;
        CommonMenuMes2.rows = 4;
        CommonMenuMes2.mes_no[0] = insert;
    } else {
        CommonMenuMes2.buff = g_floor_messages;
        CommonMenuMes2.rows = 2;
    }
    CommonMenuMes2.MakeMesWin(message);
}

} // namespace

void SetFloorSelect(ui::node::ScreenValues &values, int alpha) {
    SetFloorBoard(values, alpha);
    SetFloorCursor(values);
}

namespace {

void DunEnterDraw() {
    setbilinear(0);
    int alpha = 0x80;

    if (DEnterMenu.state == DUN_ENTER_FADE_IN && DEnterMenu.textures_ready != 0) {
        alpha = DEnterMenu.counter * 6;
    }

    alpha = std::clamp(alpha, 0, 0x80);

    if (DEnterMenu.textures_ready != 0 && DEnterMenu.state != DUN_ENTER_DIRECT) {
        g_floor_select_active = true;
        MenuTextureReload(DEnterMenu.texture_block);
        DrawDunEnterBack(alpha);
        SetFloorBoard(FloorSelectScreen().Values(), alpha);
        CursorVibeCnt++;

        if (CursorVibeCnt > 0x107AC0) {
            CursorVibeCnt = 0;
        }

        SetFloorCursor(FloorSelectScreen().Values());
        DrawGameScreen(FloorSelectScreen());

        MenuTextureReload(CommonMenuMes2.tex_block);
        DrawLimitMarks(alpha);
        ShowFloorMessage();
        CommonMenuMes2.stay_frame = true;
        CommonMenuMes2.edge_alpha = alpha;
        CommonMenuMes2.text_y = 0x16c;
        const int half_width = CommonMenuMes2.char_width >> 1;
        GetMenuCommonPutXY(&CommonMenuMes2, 0x148 - half_width);
        CommonMenuMes2.Step();
        CommonMenuMes2.DrawMesWin();

        if (g_leave.open || g_leave.chosen) {
            g_leave.chosen_frames = g_leave.chosen ? g_leave.chosen_frames + 1 : 0;
            ui::ConfirmModal::Draw(LeaveTitle(), "", LocalizeText("battlemenu.quit.yes", "YES"), LocalizeText("battlemenu.quit.no", "NO"),
                                   g_leave.choice, g_leave_cursor, alpha, ui::WindowPreset::DarkTranslucent, g_leave.chosen ? 0 : -1,
                                   g_leave.chosen_frames <= kLeaveLitFrames);
        }
    } else {
        ui::ScreenFill::Draw(0, 0, 0, 0x80);
    }

    int cover = 0x80;

    switch (DEnterMenu.state) {
        case DUN_ENTER_FADE_IN:
            cover = 0x80 - DEnterMenu.counter * 6;
            break;
        case DUN_ENTER_FADE_OUT:
            cover = DEnterMenu.counter * 9;
            break;
        default:
            break;
    }

    cover = std::clamp(cover, 0, 0x80);

    switch (DEnterMenu.state) {
        case DUN_ENTER_FADE_IN:
        case DUN_ENTER_FADE_OUT:
            ui::ScreenFill::Draw(0, 0, 0, cover);
            break;
        default:
            break;
    }

    setbilinear(1);
}

void DrawDunEnterBack(int alpha) {
    ui::Picture::DrawScreen(TexManager.GetTexture("frame", -1), 0x80);
    ui::ScreenFill::Draw(10, 10, 10, (alpha * 4) >> 7);
}

/**
 * The floor whose row is under (x, y), as the board draws the rows now; -1 for none.
 */
int FloorUnder(float x, float y) {
    if (!FloorSelectScreen().PlaceOf("floor_select/list").Contains({x, y})) {
        return -1;
    }
    const int floor = static_cast<int>(std::floor((y - static_cast<float>(static_cast<int>(DEnterMenu.list_y))) / kRowStride));
    return floor >= 0 && floor < DEnterMenu.floor_count ? floor : -1;
}

} // namespace

std::vector<std::pair<std::string, std::string>> FloorSelectStrings() {
    return {
        {"dungeon.floor_select.leave", "Leave dungeon?"},
    };
}

bool FloorSelectPointerUpdate() {
    if (!std::exchange(g_floor_select_active, false)) {
        return !g_floor_pointer.Close();
    }
    if (!g_floor_pointer.IsOpen()) {
        g_floor_pointer.Open();
    }
    const ui::MenuPointerTake take = g_floor_pointer.Take(g_floor_hand.X(), g_floor_hand.Y());
    ui::MenuPointerShow(&g_floor_pointer);
    if (DEnterMenu.state != DUN_ENTER_SELECT || !take.pointing) {
        return true;
    }
    if (g_leave.open) {
        const int answer = ui::ConfirmModal::Hit(LeaveTitle(), "", g_floor_pointer.x, g_floor_pointer.y);
        if (answer >= 0 && take.moved && answer != g_leave.choice) {
            g_leave.choice = answer;
            ComMenuSePlay(MENU_SOUND_CURSOR);
        }
        if ((take.clicked & 1) != 0 && answer >= 0) {
            ui::MenuPointerPress(kInputCross);
        }
        if ((take.clicked & 2) != 0) {
            ui::MenuPointerPress(kInputCircle);
        }
        return true;
    }

    // A hover puts the cursor on the floor under it, the rows in view following; the left button goes
    // down to it; the wheel moves a floor, as Up and Down do.
    const int hit = FloorUnder(g_floor_pointer.x, g_floor_pointer.y);
    if (hit >= 0 && take.moved && take.wheel == 0.0f) {
        if (hit != DEnterMenu.selected_floor) {
            DEnterMenu.selected_floor = static_cast<s8>(hit);
            DEnterMenu.scroll_top = static_cast<s8>(std::clamp<int>(DEnterMenu.scroll_top, hit - 4, hit));
            ComMenuSePlay(MENU_SOUND_CURSOR);
        }
        if ((take.clicked & 1) != 0) {
            ui::MenuPointerPress(kInputCross);
        }
    }
    if ((take.clicked & 2) != 0) {
        ui::MenuPointerPress(kInputCircle);
    }
    if (take.wheel != 0.0f) {
        ui::MenuPointerPress(take.wheel > 0.0f ? kInputUp : kInputDown);
    }
    return true;
}

/**
 * Texture block the character change menu loads its pictures into.
 */
s16 CharaChangeTexBlock;

/**
 * Set once the character change menu's files have been read.
 */
s16 CharaChangeReadFlag;

/**
 * Status of the party the character change menu picks from.
 */
CDngStatusData *ChangeStatusDataPt;

char chara_change_frame_image[] __attribute__((section(".rodata"))) = "#frame_image#640#" SCREEN_HEIGHT_STR "#4";

namespace {

/**
 * Buffer past the character change menu's pictures, where its models are read.
 */
u_long128 *chara_change_buf;

/** Model the item preview shows. */
CFrame *ItemPolyView;

/** Set while the debug item preview is shown. */
int MDebugItemPolyViewFlag;

/** Set once the item preview's files have been read. */
int polyreadflag;

/**
 * Places the character change menu's cursor on its selected row.
 */
void SetChangeMenuCursor() {
    ChangeMenu.cursor_x = CommonMenuMes3.text_x - 0x1C;
    ChangeMenu.cursor_y = CommonMenuMes3.text_y - 4 + ChangeMenu.cursor_row * 24;
}

/**
 * Makes a character the party's leader.
 */
void SetStatusChara(CDngStatusData *status, s8 chara) {
    status->cur_chara = chara;
}

} // namespace

float changeMenu_long = 60.0f;

namespace {

// How far the ring of the quick change and the element picker stands from its middle once it's open.
constexpr float kRingWidth = 60.0f;

} // namespace

void StartQuickChange(u_long128 *buffer, int texture_block, int mode) {
    LOADTEXTURE_INFO2 table[] = {
        {chara_change_frame_image, 0, 0},
        {nullptr,                  0, 0},
    };
    table[0].block_no = texture_block;
    TexManager.DeleteTextureBlock(texture_block);
    TexManager.CleanUpTextureList();
    TexManager.LoadTextureBlockEX(-1, table);
    chara_change_buf = MenuCalcBufAlignment(buffer);
    StartReadBG();
    LoadFileBGMenuData("quickchr.pac", chara_change_buf);
    CharaChangeReadFlag = 0;
    ReadBG();
    ChangeStatusDataPt = reinterpret_cast<CDngStatusData *>(UserStatus);

    if (ChangeStatusDataPt == nullptr) {
        return;
    }

    ChangeMenu.selected = ChangeStatusDataPt->cur_chara;
    ItemVolumeStep.CheckItemVolume();
    ChangeMenu.unk_4c = 0;
    StayTex = TexManager.GetTexture("stayframe", -1);
    CommonMenuMes3.text_x = 200;
    CommonMenuMes3.text_y = 190;
    changeMenu_long = 60.0f;
    ChangeMenu.mode = mode;
    ChangeMenu.cursor_row = 0;
    ChangeMenu.change_blocked = 0;
    auto     *status = reinterpret_cast<CUserStatus *>(ChangeStatusDataPt);
    const int zone = status->res_limit_zone_current;

    if (zone < 6 && zone >= 0) {
        ChangeMenu.change_blocked = 1;
    } else if (status->cur_chara == CHARA_OSMOND && BtActStatus.ground_kind == 10) {
        ChangeMenu.change_blocked = 2;
    }

    if (ChangeMenu.mode != 0) {
        ChangeMenu.step = CharaChangeStep::ItemPrompt;
        SetChangeMenuCursor();
    } else {
        ChangeMenu.step = CharaChangeStep::Select;

        if (ChangeMenu.change_blocked == 1) {
            ChangeMenu.cursor_row = 1;
            SetChangeMenuCursor();
        } else if (ChangeMenu.change_blocked == 2) {
            std::println(" not change area ");
            ChangeMenu.cursor_row = 1;
            SetChangeMenuCursor();
        }
    }

    ChangeMenu.party_size = ChangeStatusDataPt->party_size;
    ChangeMenu.reset_on_open = 0;
    float step = TWO_PI / ChangeMenu.party_size;

    for (int i = 0; i < ChangeMenu.party_size; i++) {
        ChangeMenu.ring_slot[i] = i - ChangeMenu.selected;

        if (ChangeMenu.ring_slot[i] < 0) {
            ChangeMenu.ring_slot[i] += ChangeMenu.party_size;
        }

        float angle = PI + step * ChangeMenu.ring_slot[i];
        ChangeMenu.ring_pos[i][0] = changeMenu_long * cos(angle);
        ChangeMenu.ring_pos[i][1] = changeMenu_long * sin(angle);
    }

    GamePad.SetAutoRepeat(PAD_DPAD, 30, 5);
    GamePad.MenuModeOn(0x78);
    CharaChangeTexBlock = texture_block;
}

namespace {

int CharaChangeLoopRetail() {
    if (ReadBGSync() == 0 && CharaChangeReadFlag == 0) {
        LOADTEXTURE_INFO2 table[] = {
            {chara_change_frame_image, 0, 0},
            {nullptr,                  0, 0},
            {nullptr,                  0, 0},
        };
        table[0].block_no = CharaChangeTexBlock;
        table[1].block_no = CharaChangeTexBlock;
        BG_READ_INFO *file = GetReadBGFile(0);

        if (file == nullptr) {
            return 1;
        }

        table[1].name = reinterpret_cast<char *>(GetPackFile(reinterpret_cast<u_int *>(file->buffer), const_cast<char *>("quickchr.img"), nullptr));
        TexManager.DeleteTextureBlock(CharaChangeTexBlock);
        TexManager.CleanUpTextureList();
        TexManager.LoadTextureBlockEX(-1, table);
        chara_change_buf = file->buffer + (file->size >> 4) + 4;
        chara_change_buf = MenuCalcBufAlignment(chara_change_buf);
        CharaChangeReadFlag = 1;
        InitMenuMesSet(MENU_MES_SET_ALLMENU, reinterpret_cast<s16 *>(GetPackFile(reinterpret_cast<u_int *>(file->buffer), const_cast<char *>("qchr.mes"), nullptr)));
        CommonMenuMes3.auto_pos = MES_POS_NONE;
        CommonMenuMes3.Preset(MES_PRESET_SYSTEM);
        int message = 1;

        if (ChangeMenu.change_blocked == 1) {
            message = 4;
        }

        if (ChangeMenu.change_blocked == 2) {
            message = 5;
        }

        CommonMenuMes3.MakeMesWin(message);
        CommonMenuMes1.Preset(MES_PRESET_SYSTEM);
        CommonMenuMes1.MakeMesWin(3);
    }

    int result = 0;

    if (CharaChangeReadFlag != 0) {
        result = CharaChangeKey();
    }

    CharaChangeDraw();
    ItemVolumeStep.LoopStep(60);

    if (result != 0) {
        MenuTextureReload(CharaChangeTexBlock);
        DngActiveWeaponTextureCopy();
        CharaChangeReadFlag = 0;
        ItemVolumeStep.CheckItemVolume();
        GamePad.MenuModeOff();
        GamePad.AutoRepeatOff();
        TexManager.DeleteTextureBlock(CharaChangeTexBlock);
        TexManager.CleanUpTextureList();
        LOADTEXTURE_INFO2 restore[] = {
            {chara_change_frame_image, 0, 0},
            {nullptr,                  0, 0},
        };
        restore[0].block_no = CharaChangeTexBlock;
        TexManager.LoadTextureBlockEX(-1, restore);
    }

    return result;
}

/**
 * Runs CharaChangeLoopRetail, and when DC_PERF_CHARACTER_SWITCH is 1 reports on stderr what the
 * frame changed and how long its loading work took.
 */
int CharaChangeLoopTraced() {
    static const bool trace = [] {
        const char *value = std::getenv("DC_PERF_CHARACTER_SWITCH");
        return value != nullptr && std::string_view(value) == "1";
    }();
    if (!trace) {
        return CharaChangeLoopRetail();
    }
    namespace profile = platform::load_profile;
    static unsigned long long ordinal = 0;
    const std::int64_t        frame = app::GameFrameCount();
    const auto                buttons = InputGetPad(0).buttons;
    const int                 character_before = ChangeStatusDataPt == nullptr ? -1 : ChangeStatusDataPt->cur_chara;
    const int                 preview_before = charachangeid;
    const int                 read_before = CharaChangeReadFlag;
    const auto                work_before = profile::counters;
    const profile::Activation activation;
    const auto                started = std::chrono::steady_clock::now();
    const int                 result = CharaChangeLoopRetail();
    const auto                finished = std::chrono::steady_clock::now();
    const int                 character_after = ChangeStatusDataPt == nullptr ? -1 : ChangeStatusDataPt->cur_chara;
    std::fprintf(stderr,
                 "perf character party_loop ordinal %llu frame %lld buttons %u "
                 "character_before %d character_after %d preview_before %d preview_after %d "
                 "menu_ready_before %d menu_ready_after %d result %d wall_ms %.6f "
                 "background_read_ms %.6f metadata_ms %.6f png_ms %.6f texture_api_ms %.6f "
                 "visual_build_ms %.6f mesh_finish_ms %.6f\n",
                 ++ordinal, static_cast<long long>(frame), static_cast<unsigned>(buttons), character_before,
                 character_after, preview_before, static_cast<int>(charachangeid), read_before,
                 static_cast<int>(CharaChangeReadFlag), result,
                 std::chrono::duration<double, std::milli>(finished - started).count(),
                 profile::MillisecondsSince(work_before, profile::Kind::BackgroundRead),
                 profile::MillisecondsSince(work_before, profile::Kind::Metadata),
                 profile::MillisecondsSince(work_before, profile::Kind::Png),
                 profile::MillisecondsSince(work_before, profile::Kind::Texture),
                 profile::MillisecondsSince(work_before, profile::Kind::Visual),
                 profile::MillisecondsSince(work_before, profile::Kind::Mesh));
    return result;
}

} // namespace

/* The dungeon's quick-change menu, opened with D-pad Up, as a picker for the equipped weapon's
   element: the ring holds a stone for each element the weapon's attachments give it and, where
   the weapon may go without one, a grey synth sphere for none. X takes the highlighted element,
   circle leaves. SELECT still opens the party.

   The picker rides on the character menu: StartQuickChange reads the menu's pack and sets the pad
   up as it does for the party, and the dungeon calls CharaChangeLoop each frame until it returns
   non-zero. The pack's quickchr.img holds wepicon, the item icon sheet, whose attachment icons
   start at cell 120: the five element stones of items 81 to 85, an empty cell for dummy item 86,
   and from cell 129 the synth sphere. The empty cell takes a grey copy of the sphere before the
   sheet is loaded. The chosen element is set the way the weapon menu sets it, on the equipped
   weapon's record, and applied as the dungeon applies a weapon change: SetWeaponAttachStatus
   rebuilds the live weapon and SetWeaponColor its trail. Ruby's shot is a model for each element,
   reloaded as a character load does. */

namespace {

// The ring's cursor, round its front and beside it, wherever the ring has opened to from its settled width.
void SetRingFrame(ui::node::ScreenValues &values, const std::string &under, const ui::node::Rect2 &settled) {
    SetCursorFrame(values, under, settled.x + kRingWidth - changeMenu_long, settled.y, static_cast<int>(settled.w), static_cast<int>(settled.h), 0, StayTex, 0x80);
}

ui::node::Vec2 RingHand(const ui::node::Rect2 &settled) { return {settled.x + kRingWidth - changeMenu_long, settled.y}; }

void StepCursorVibe() {
    CursorVibeCnt++;

    if (CursorVibeCnt > 1080000) {
        CursorVibeCnt = 0;
    }
}

constexpr int kIconSize = 32;
constexpr int kCellSize = 48;
constexpr int kStoneCell = 120;
constexpr int kNoneCell = 125;
constexpr int kSphereCell = 129;
constexpr int kSheetWidth = 256;
constexpr int kSheetHeight = 640;
constexpr int kTurnFrames = 20;
// The character menu's exit after a change: its LOADING and LOADED steps count to 0x11 each frame.
constexpr int kCloseFrames = 0x11;

enum class PickerStep : int {
    Select,
    Turning,
    Closing,
};

struct ElementPicker {
    bool       requested;
    bool       loaded;
    bool       changed;
    int        count;
    s8         elements[6];
    int        selected;
    PickerStep step;
    float      turn_frame;
    float      turn_direction;
    int        close_frame;
    int        ring_slot[6];
    float      ring_pos[6][2];
    CTexture  *icons;
};

ElementPicker g_picker;

u32 Read32(const u8 *data) {
    return data[0] | (data[1] << 8) | (data[2] << 16) | (static_cast<u32>(data[3]) << 24);
}

u16 Read16(const u8 *data) {
    return data[0] | (data[1] << 8);
}

// Where a pixel of a PSMT8 image sits in its data, the GS's block order.
int Psmt8Offset(int x, int y, int width) {
    int block = (y & ~0xF) * width + (x & ~0xF) * 2;
    int swap = (((y + 2) >> 2) & 1) * 4;
    int row = (((y & ~3) >> 1) + (y & 1)) & 7;
    int column = row * width * 2 + ((x + swap) & 7) * 4;
    return block + column + ((y >> 1) & 1) + ((x >> 2) & 2);
}

// Where an index's colour sits in a PSMT8 image's CLUT, which the GS reads in CSM1 order.
int Csm1Index(int index) {
    return (index & ~0x18) | ((index & 0x08) << 1) | ((index & 0x10) >> 1);
}

// The wepicon sheet's pixels and CLUT in an IM2 bank, or false where the bank has no 256 by 640
// eight-bit sheet of that name.
bool FindIconSheet(u8 *bank, u8 **pixels, u8 **clut) {
    if (bank == nullptr || std::memcmp(bank, "IM2", 3) != 0) {
        return false;
    }

    u32 count = Read32(bank + 4);

    for (u32 i = 0; i < count; i++) {
        u8         *entry = bank + 0x10 + static_cast<std::size_t>(i) * 0x30;
        const char *name = reinterpret_cast<const char *>(entry);

        if (std::string_view(name, strnlen(name, 32)) != "wepicon") {
            continue;
        }

        u8 *tim = bank + Read32(entry + 0x20);
        u8 *picture = tim + 0x10;

        if (std::memcmp(tim, "TIM2", 4) != 0 || picture[0x13] != 5 || Read16(picture + 0x0E) != 256 || Read16(picture + 0x14) != kSheetWidth || Read16(picture + 0x16) != kSheetHeight) {
            return false;
        }

        *pixels = picture + Read16(picture + 0x0C);
        *clut = *pixels + static_cast<std::ptrdiff_t>(kSheetWidth) * kSheetHeight;
        return true;
    }

    return false;
}

// Copies the synth sphere's cell to the empty one with each pixel the nearest grey the CLUT has,
// alpha kept.
void MakeNoneIcon(u8 *bank) {
    u8 *pixels = nullptr;
    u8 *clut = nullptr;

    if (!FindIconSheet(bank, &pixels, &clut)) {
        std::puts("quickchr.img: no wepicon sheet; the element picker's none cell stays empty");
        return;
    }

    int from_x = kSphereCell % 8 * kIconSize;
    int from_y = kSphereCell / 8 * kIconSize;
    int to_x = kNoneCell % 8 * kIconSize;
    int to_y = kNoneCell / 8 * kIconSize;

    for (int y = 0; y < kIconSize; y++) {
        for (int x = 0; x < kIconSize; x++) {
            const u8 *colour = clut + static_cast<std::size_t>(Csm1Index(pixels[Psmt8Offset(from_x + x, from_y + y, kSheetWidth)])) * 4;
            int       grey = (colour[0] * 299 + colour[1] * 587 + colour[2] * 114) / 1000;
            int       alpha = colour[3];
            int       best = 0;
            int       best_distance = 0x7FFFFFFF;

            for (int i = 0; i < 256; i++) {
                const u8 *entry = clut + static_cast<std::size_t>(Csm1Index(i)) * 4;
                int       r = entry[0] - grey;
                int       g = entry[1] - grey;
                int       b = entry[2] - grey;
                int       a = entry[3] - alpha;
                int       distance = r * r + g * g + b * b + 16 * a * a;

                if (distance < best_distance) {
                    best_distance = distance;
                    best = i;
                }
            }

            pixels[Psmt8Offset(to_x + x, to_y + y, kSheetWidth)] = static_cast<u8>(best);
        }
    }
}

// The weapon menu's rule: a weapon that needs an element (Ruby's, four of Osmond's guns) cannot go without one.
bool MayGoWithoutElement(int weapon_no) {
    return !item::TraitsOf(weapon_no).needs_element;
}

WEAPON_HAVE *EquippedWeapon() {
    CDngStatusData *status = SaveData->GetDngStatus();
    return status != nullptr ? dc::game::EquippedWeapon(*status, status->cur_chara) : nullptr;
}

void PlaceRing() {
    float step = TWO_PI / g_picker.count;
    float turn = 0.0f;

    if (g_picker.step == PickerStep::Closing) {
        turn = step / kTurnFrames * g_picker.close_frame;
    } else if (g_picker.step == PickerStep::Turning) {
        turn = step / kTurnFrames * g_picker.turn_frame;

        if (g_picker.turn_direction < 0.0f) {
            turn = -turn;
        }
    }

    for (int i = 0; i < g_picker.count; i++) {
        float angle = PI + step * g_picker.ring_slot[i] + turn;
        g_picker.ring_pos[i][0] = changeMenu_long * cos(angle);
        g_picker.ring_pos[i][1] = changeMenu_long * sin(angle);
    }
}

// The elements on offer, in the order of the stones: those the weapon has, then none where the
// weapon may go without one or has nothing else. Returns how many.
int ElementChoices(std::span<s8> choices) {
    WEAPON_HAVE *weapon = EquippedWeapon();
    int          count = 0;

    for (int i = 0; i < 5; i++) {
        if (NowWeaponHave->elem[i] > 0) {
            choices[count++] = i;
        }
    }

    if (count == 0 || (weapon != nullptr && MayGoWithoutElement(weapon->item_no))) {
        choices[count++] = WEAPON_ELEMENT_NONE;
    }

    return count;
}

// The elements on offer, with the weapon's own at the front of the ring.
void SetUpRing() {
    int current = NowWeaponHave->best_elem;

    g_picker.count = ElementChoices(g_picker.elements);

    g_picker.selected = 0;

    for (int i = 0; i < g_picker.count; i++) {
        if (g_picker.elements[i] == current || (g_picker.elements[i] == WEAPON_ELEMENT_NONE && (current < 0 || current > 4))) {
            g_picker.selected = i;
        }
    }

    for (int i = 0; i < g_picker.count; i++) {
        g_picker.ring_slot[i] = i - g_picker.selected;

        if (g_picker.ring_slot[i] < 0) {
            g_picker.ring_slot[i] += g_picker.count;
        }
    }

    g_picker.step = PickerStep::Select;
    g_picker.turn_frame = 0.0f;
    g_picker.turn_direction = 0.0f;
    g_picker.close_frame = 0;
    g_picker.changed = false;
    PlaceRing();
}

// The menu's textures, once the pack is in: what the character menu's first frame loads, with the
// none cell made first.
bool LoadTextures() {
    if (ReadBGSync() != 0 || CharaChangeReadFlag != 0) {
        return CharaChangeReadFlag != 0;
    }

    BG_READ_INFO *file = GetReadBGFile(0);

    if (file == nullptr) {
        return false;
    }

    LOADTEXTURE_INFO2 table[] = {
        {.name = chara_change_frame_image, .block_no = CharaChangeTexBlock, .mipmap = 0},
        {.name = nullptr,                  .block_no = CharaChangeTexBlock, .mipmap = 0},
        {.name = nullptr,                  .block_no = 0,                   .mipmap = 0},
    };
    table[1].name = reinterpret_cast<char *>(GetPackFile(reinterpret_cast<u_int *>(file->buffer), const_cast<char *>("quickchr.img"), nullptr));
    MakeNoneIcon(reinterpret_cast<u8 *>(table[1].name));
    TexManager.DeleteTextureBlock(CharaChangeTexBlock);
    TexManager.CleanUpTextureList();
    TexManager.LoadTextureBlockEX(-1, table);
    g_picker.icons = TexManager.GetTexture(const_cast<char *>("wepicon"), -1);
    CharaChangeReadFlag = 1;
    return true;
}

void Turn(int direction) {
    g_picker.selected -= direction;

    if (g_picker.selected < 0) {
        g_picker.selected = g_picker.count - 1;
    }

    if (g_picker.selected >= g_picker.count) {
        g_picker.selected = 0;
    }

    g_picker.turn_direction = static_cast<float>(direction);
    g_picker.turn_frame = 0.0f;
    g_picker.step = PickerStep::Turning;
    ComMenuSePlay(MENU_SOUND_CURSOR);
}

// 1 when the picker closes.
int PickerKey() {
    if (g_picker.step == PickerStep::Closing) {
        g_picker.close_frame++;
        return g_picker.close_frame > kCloseFrames ? 1 : 0;
    }

    if (g_picker.step == PickerStep::Turning) {
        g_picker.turn_frame += 1.0f;

        if (g_picker.turn_frame > kTurnFrames) {
            for (int i = 0; i < g_picker.count; i++) {
                g_picker.ring_slot[i] += static_cast<int>(g_picker.turn_direction);

                if (g_picker.ring_slot[i] >= g_picker.count) {
                    g_picker.ring_slot[i] = 0;
                }

                if (g_picker.ring_slot[i] < 0) {
                    g_picker.ring_slot[i] = g_picker.count - 1;
                }
            }

            g_picker.step = PickerStep::Select;
            g_picker.turn_frame = 0.0f;
            g_picker.turn_direction = 0.0f;
        }

        PlaceRing();
        return 0;
    }

    if (GamePad.Down(PAD_CROSS)) {
        WEAPON_HAVE *weapon = EquippedWeapon();
        s8           element = g_picker.elements[g_picker.selected];

        if (weapon != nullptr && weapon->best_elem != element) {
            weapon->best_elem = element;
            g_picker.changed = true;
        }

        // The ring leaves as the character menu's does after a change: spreading, turning and
        // fading out.
        ComMenuSePlay(MENU_SOUND_CONFIRM);
        g_picker.step = PickerStep::Closing;
        g_picker.close_frame = 0;
        return 0;
    }

    if (GamePad.Down(PAD_CIRCLE)) {
        ComMenuSePlay(MENU_SOUND_REFUSE);
        return 1;
    }

    if (g_picker.count > 1) {
        if (GamePad.Down(PAD_UP | PAD_RIGHT)) {
            Turn(1);
        } else if (GamePad.Down(PAD_DOWN | PAD_LEFT)) {
            Turn(-1);
        }
    }

    return 0;
}

void PickerDraw() {
    setbilinear(0);
    FrameImageDraw(100, 0x80);

    if (CharaChangeReadFlag != 0 && g_picker.icons != nullptr) {
        static ui::node::GameScreen screen("game:element_picker");
        ui::node::ScreenValues     &values = screen.Values();
        const bool                  closing = g_picker.step == PickerStep::Closing;
        const int                   alpha = closing ? std::max(0x80 - g_picker.close_frame * 4, 0) : 0x80;

        if (closing) {
            changeMenu_long += g_picker.close_frame;
            PlaceRing();
        }

        const ui::node::Rect2 ring = screen.PlaceOf("element_picker/ring");
        constexpr int         inset = (kCellSize - kIconSize) / 2;
        values.Set("elements", static_cast<double>(g_picker.count));
        for (int i = 0; i < g_picker.count; i++) {
            const std::string element = std::format("elements.{}.", i);
            const int         cell = g_picker.elements[i] == WEAPON_ELEMENT_NONE ? kNoneCell : kStoneCell + g_picker.elements[i];
            values.Set(element + "place", ui::node::Vec2{static_cast<float>(static_cast<int>(ring.x + g_picker.ring_pos[i][0] + inset)),
                                                         static_cast<float>(static_cast<int>(ring.y + g_picker.ring_pos[i][1] + inset))});
            values.Set(element + "cell", ui::node::Rect2{static_cast<float>(cell % 8 * kIconSize), static_cast<float>(cell / 8 * kIconSize), kIconSize, kIconSize});
            values.Set(element + "alpha", static_cast<double>(MenuAlpha(alpha)));
        }

        values.Set("has_cursor", !closing);
        if (!closing) {
            SetRingFrame(values, "cursor.frame.", screen.PlaceOf("element_picker/ring_cursor"));
            StepCursorVibe();
            const ui::node::Vec2 hand = RingHand(screen.PlaceOf("element_picker/ring_hand"));
            SetCursorHand(values, "cursor.hand.", static_cast<int>(hand.x), static_cast<int>(hand.y), 1, 0x40);
        }

        MenuTextureReload(CharaChangeTexBlock);
        DrawGameScreen(screen);
    }

    setbilinear(1);
}

// What the character menu does on its way out, then the element applied to the live weapon.
void ClosePicker() {
    MenuTextureReload(CharaChangeTexBlock);
    DngActiveWeaponTextureCopy();
    CharaChangeReadFlag = 0;
    ItemVolumeStep.CheckItemVolume();
    GamePad.MenuModeOff();
    GamePad.AutoRepeatOff();
    TexManager.DeleteTextureBlock(CharaChangeTexBlock);
    TexManager.CleanUpTextureList();
    LOADTEXTURE_INFO2 restore[] = {
        {.name = chara_change_frame_image, .block_no = CharaChangeTexBlock, .mipmap = 0},
        {.name = nullptr,                  .block_no = 0,                   .mipmap = 0},
    };
    TexManager.LoadTextureBlockEX(-1, restore);
    g_picker.requested = false;
    g_picker.loaded = false;

    if (!g_picker.changed) {
        return;
    }

    SetWeaponAttachStatus(NowWeaponHave);
    SetWeaponColor();
    int chara = UserStatus->cur_chara;

    if (chara == CHARA_RUBY) {
        BT_SHOT_EFFECT *effect = Get_Main_EffectPtr(chara, NowWeaponHave->best_elem);
        std::string     path = std::string("dun/mainchara/wep_eff/") + reinterpret_cast<const char *>(effect) + ".chr";
        LoadFile(path.data(), read_buffer, nullptr);
        wait_now_loading_vsync();
        MainChara_Effect(effect, read_buffer, 0);
    }
}

} // namespace

bool ElementPickerHasChoice() {
    auto choices = std::make_unique<s8[]>(6);
    return ElementChoices(std::span(choices.get(), 6)) >= 2;
}

void QuickChangeOpenElements(bool elements) {
    g_picker.requested = elements;
    g_picker.loaded = false;
}

int CharaChangeLoop() {
    if (!g_picker.requested) {
        return CharaChangeLoopTraced();
    }

    if (!g_picker.loaded) {
        SetUpRing();
        g_picker.loaded = true;
    }

    int result = 0;

    if (LoadTextures()) {
        result = PickerKey();
    }

    PickerDraw();
    ItemVolumeStep.LoopStep(60);

    if (result != 0) {
        ClosePicker();
    }

    return result;
}

int CharaChangeKey() {
    int result = 0;

    ReadBG();

    switch (ChangeMenu.step) {
        case CharaChangeStep::Loading:
            ChangeMenu.unk_4c++;

            if (ReadBGSync() == 0 && ChangeMenu.unk_4c > 0x10) {
                BtMenuLoadChara();
                StartReadBG();
                CharaChangeInitToGL2(0);
                ChangeMenu.step = CharaChangeStep::Loaded;
            }

            break;
        case CharaChangeStep::Loaded:
            ChangeMenu.unk_4c++;

            if (ReadBGSync() == 0 && ChangeMenu.unk_4c > 0x10) {
                BtMenuLoad2(0);
                LockOffTargte();
                InitReadBG();
                return 1;
            }

            break;
        case CharaChangeStep::Blocked:
        case CharaChangeStep::Unk4: {
            int message = 1;

            if (ChangeMenu.change_blocked == 1) {
                message = 4;
            }

            if (ChangeMenu.change_blocked == 2) {
                message = 5;
            }

            if (CommonMenuMes3.mes_made != message) {
                CommonMenuMes3.MakeMesWin(message);
            }

            if (GamePad.Down(PAD_CIRCLE | PAD_CROSS)) {
                if (ChangeMenu.mode != 0) {
                    ChangeMenu.step = CharaChangeStep::ItemPrompt;
                    CommonMenuMes3.MakeMesWin(ChangeMenu.change_blocked == 0 ? 1 : 2);
                } else {
                    ChangeMenu.step = CharaChangeStep::Select;
                }

                ComMenuSePlay(MENU_SOUND_REFUSE);
            }

            break;
        }
        case CharaChangeStep::Turning:
            ChangeMenu.turn_frame += 1.0f;

            if (ChangeMenu.turn_frame >= 21.0f) {
                if (ChangeMenu.turn_direction > 0.0f) {
                    for (s16 &slot : ChangeMenu.ring_slot) {
                        slot++;

                        if (slot == ChangeMenu.party_size) {
                            slot = 0;
                        }
                    }
                } else {
                    for (int i = 0; i < ChangeMenu.party_size; i++) {
                        ChangeMenu.ring_slot[i]--;

                        if (ChangeMenu.ring_slot[i] == -1) {
                            ChangeMenu.ring_slot[i] = ChangeMenu.party_size - 1;
                        }
                    }
                }

                ChangeMenu.step = CharaChangeStep::Select;
                ChangeMenu.turn_frame = 0.0f;
                ChangeMenu.turn_direction = 0.0f;
            }

            break;
        case CharaChangeStep::ItemPrompt: {
            int message = 1;

            if (ChangeMenu.change_blocked == 1 || ChangeMenu.change_blocked == 2) {
                message = 2;
            }

            if (CommonMenuMes3.mes_made != message) {
                CommonMenuMes3.MakeMesWin(message);
            }

            if (GamePad.Down(PAD_UP | PAD_DOWN)) {
                if (ChangeMenu.cursor_row > 0) {
                    ChangeMenu.cursor_row = 0;
                } else {
                    ChangeMenu.cursor_row = 1;
                }

                ComMenuSePlay(MENU_SOUND_CURSOR);
            }

            if (DebugMode && GamePad.Down2(PAD_CROSS)) {
                ChangeStatusDataPt->GetItem(ITEM_STAND_IN_POWDER, 0);
            }

            if (GamePad.Down(PAD_CROSS)) {
                ITEM_PACK *pack = &ChangeStatusDataPt->item_pack;
                const int  count = GetNowItemNum(ITEM_STAND_IN_POWDER, pack);

                if (ChangeMenu.cursor_row != 0) {
                    result = 2;
                    ComMenuSePlay(MENU_SOUND_CONFIRM);
                } else if (ChangeMenu.change_blocked == 1 || ChangeMenu.change_blocked == 2) {
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                    ChangeMenu.step = CharaChangeStep::Blocked;
                    return 0;
                } else if (count > 0) {
                    ChangeMenu.step = CharaChangeStep::Select;
                    ComMenuSePlay(MENU_SOUND_CONFIRM);
                } else {
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                }
            } else if (GamePad.Down(PAD_CIRCLE)) {
                ComMenuSePlay(MENU_SOUND_REFUSE);
            }

            break;
        }
        case CharaChangeStep::Select: {
            if (GamePad.Down(PAD_CROSS)) {
                if (ChangeMenu.selected > ChangeMenu.party_size - 1) {
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                    ChangeMenu.step = CharaChangeStep::Blocked;
                    return 0;
                }

                if (ChangeMenu.change_blocked == 1) {
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                    CommonMenuMes3.MakeMesWin(4);
                    ChangeMenu.step = CharaChangeStep::Blocked;
                    return 0;
                }

                if (ChangeMenu.change_blocked == 2) {
                    CommonMenuMes3.MakeMesWin(5);
                    ChangeMenu.step = CharaChangeStep::Blocked;
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                    return 0;
                }

                CDngStatusData *status = ChangeStatusDataPt;
                int             hp = status->hp[ChangeMenu.selected];
                int             flags = status->GetActiveCharaStatus(ChangeMenu.selected);

                if (hp <= 0 || (flags & AILMENT_KNOCKED_OUT)) {
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                    return 0;
                }

                if (ChangeMenu.selected != status->cur_chara) {
                    ComMenuSePlay(MENU_SOUND_CONFIRM);
                    SetStatusChara(ChangeStatusDataPt, ChangeMenu.selected);

                    if (ChangeMenu.mode == 1) {
                        ChangeStatusDataPt->LostItem(ITEM_STAND_IN_POWDER);
                    }

                    ChangeMenu.unk_4c = 0;
                    ChangeMenu.step = CharaChangeStep::Loading;
                    ChangeMenu.mode = 0;
                    return 0;
                }

                ComMenuSePlay(MENU_SOUND_CONFIRM);
            } else if (GamePad.Down(PAD_CIRCLE)) {
                if (ChangeStatusDataPt->hp[ChangeStatusDataPt->cur_chara] < 0 || ChangeMenu.mode != 0) {
                    ChangeMenu.step = CharaChangeStep::ItemPrompt;
                    ChangeMenu.cursor_row = 0;
                    ChangeMenu.cursor_x = CommonMenuMes3.text_x - 0x1E;
                    ChangeMenu.cursor_y = CommonMenuMes3.text_y + 0x10 + ChangeMenu.cursor_row * 24;
                } else {
                    result = 1;
                }

                ComMenuSePlay(MENU_SOUND_REFUSE);
            }

            int previous = ChangeMenu.selected;

            if (GamePad.Down(PAD_UP | PAD_RIGHT)) {
                ChangeMenu.turn_direction = 1.0f;
                ChangeMenu.selected--;

                if (ChangeMenu.selected < 0) {
                    ChangeMenu.selected = ChangeMenu.party_size - 1;
                }
            }

            if (GamePad.Down(PAD_DOWN | PAD_LEFT)) {
                ChangeMenu.turn_direction = -1.0f;
                ChangeMenu.selected++;

                if (ChangeMenu.party_size - 1 < ChangeMenu.selected) {
                    ChangeMenu.selected = 0;
                }
            }

            if (previous != ChangeMenu.selected) {
                ChangeMenu.step = CharaChangeStep::Turning;
                BreakReadBG();
                u_long128 *buffer = chara_change_buf;
                CharaChangeInitToGL(buffer, ChangeMenu.selected);
                ComMenuSePlay(MENU_SOUND_CURSOR);
            }

            break;
        }
        case CharaChangeStep::Unk7:
            ChangeMenu.unk_4c += 7;

            if (ChangeMenu.unk_4c > 0xFA) {
                result = 2;
            }

            break;
    }

    return result;
}

void SetStandInPowder(ui::node::ScreenValues &values, const std::string &under, int money, int count, int alpha) {
    constexpr std::array<float, 7> kWindow = {10.6f, 10.6f, 10.6f, 14.0f, 12.0f, 11.8f, 10.7f};
    constexpr std::array<int, 7>   kShift = {0, 0, 0, 56, 28, 16, 0};
    const auto                     lang = static_cast<std::size_t>(GetMenuLangFlag());

    values.Set(under + "alpha", static_cast<double>(MenuAlpha(alpha)));
    values.Set(under + "money", static_cast<double>(money));
    SetHelpWindow(values, under + "window.", 0, 0, kWindow[lang], 0.9f, 0x80);
    // See-through, as the game rounds it.
    values.Set(under + "window.alpha", alpha > 0 ? static_cast<double>(MenuAlpha((alpha * 100) >> 7) / MenuAlpha(alpha)) : 0.0);
    values.Set(under + "times", ui::node::Vec2{static_cast<float>(168 + kShift[lang]), 52.0f});
    values.Set(under + "count_end", ui::node::Vec2{static_cast<float>(198 + kShift[lang] + 6 * GetNumberKeta(count)), 52.0f});
    values.Set(under + "count", static_cast<double>(count));
}

void CharaChangeDraw() {
    setbilinear(0);
    FrameImageDraw(100, 0x80);

    if (CharaChangeReadFlag != 0) {
        TexManager.GetTexture("stayframe", -1);
        int alpha = 0x80;

        switch (ChangeMenu.step) {
            case CharaChangeStep::Loaded:
            case CharaChangeStep::Loading:
                alpha = std::max(0x80 - ChangeMenu.unk_4c * 4, 0);

                break;
            default:
                break;
        }

        const float step = TWO_PI / ChangeMenu.party_size;

        switch (ChangeMenu.step) {
            case CharaChangeStep::Loaded:
            case CharaChangeStep::Loading: {
                changeMenu_long += ChangeMenu.unk_4c;
                float turn = step / 20.0f;

                if (ChangeMenu.turn_direction < 0.0f) {
                    turn = -turn;
                }

                for (int i = 0; i < ChangeMenu.party_size; i++) {
                    const float angle = PI + (step * ChangeMenu.ring_slot[i] + turn * ChangeMenu.unk_4c);
                    ChangeMenu.ring_pos[i][0] = changeMenu_long * cos(angle);
                    ChangeMenu.ring_pos[i][1] = changeMenu_long * sin(angle);
                }

                break;
            }
            case CharaChangeStep::Turning: {
                float turn = step / 20.0f;

                if (ChangeMenu.turn_direction < 0.0f) {
                    turn = -turn;
                }

                for (int i = 0; i < ChangeMenu.party_size; i++) {
                    const float angle = PI + (step * ChangeMenu.ring_slot[i] + turn * ChangeMenu.turn_frame);
                    ChangeMenu.ring_pos[i][0] = changeMenu_long * cos(angle);
                    ChangeMenu.ring_pos[i][1] = changeMenu_long * sin(angle);
                }

                break;
            }
            default:
                break;
        }

        static ui::node::GameScreen screen("game:quick_change");
        ui::node::ScreenValues     &values = screen.Values();
        const ui::node::Rect2       ring = screen.PlaceOf("quick_change/ring");

        values.Set("members", static_cast<double>(ChangeMenu.party_size));
        for (int chara = 0; chara < ChangeMenu.party_size; chara++) {
            const std::string member = std::format("members.{}.", chara);
            const bool        down = ChangeStatusDataPt != nullptr && ChangeStatusDataPt->hp[chara] <= 0;
            values.Set(member + "place", ui::node::Vec2{static_cast<float>(static_cast<int>(ring.x + ChangeMenu.ring_pos[chara][0])),
                                                        static_cast<float>(static_cast<int>(ring.y + ChangeMenu.ring_pos[chara][1]))});
            values.Set(member + "face", ui::node::Rect2{static_cast<float>(chara % 3 * 0x30), chara > 2 ? 48.0f : 0.0f, 48.0f, 48.0f});
            values.Set(member + "colour", MenuGrey(down ? 0x40 : 0x80, alpha));
        }

        const bool changing = ChangeMenu.step == CharaChangeStep::Loaded || ChangeMenu.step == CharaChangeStep::Loading;
        const bool refused = ChangeMenu.step == CharaChangeStep::Blocked || ChangeMenu.step == CharaChangeStep::Unk4;
        const bool has_cursor = !changing && !refused;
        const bool has_message = ChangeMenu.step == CharaChangeStep::ItemPrompt || refused;

        values.Set("has_frame", has_cursor);
        if (has_cursor) {
            SetRingFrame(values, "cursor.frame.", screen.PlaceOf("quick_change/ring_cursor"));
        }

        values.Set("has_message", has_message);
        // The message stays the game's window until message windows are on the framework, and the hand goes by its layout.
        values.Set("message", ui::node::ScreenStep([](ui::node::Canvas &, const ui::node::Color &) {
                       AllFadeForMenu(0x40);
                       CommonMenuMes3.stay_frame = true;
                       CommonMenuMes3.auto_pos = MES_POS_CENTRE;
                       MenuTextureReload(CommonMenuMes3.tex_block);
                       CommonMenuMes3.Step();
                       CommonMenuMes3.DrawMesWin();
                       int x = CommonMenuMes3.text_x - 0x1E;
                       int y = CommonMenuMes3.text_y + 0x10 + ChangeMenu.cursor_row * 0x18;
                       ChangeMenu.cursor_x += (x - ChangeMenu.cursor_x) / 4.0f;
                       ChangeMenu.cursor_y += (y - ChangeMenu.cursor_y) / 4.0f;
                   }));
        values.Set("message_hand", ui::node::ScreenStep([](ui::node::Canvas &, const ui::node::Color &) {
                       DrawMenuObjectVibe(ChangeMenu.cursor_x, ChangeMenu.cursor_y, 1, 0x40);
                   }));
        values.Set("has_message_hand", has_message && has_cursor);

        if (!has_message) {
            CommonMenuMes3.auto_pos = MES_POS_NONE;
        }

        StepCursorVibe();

        const bool has_powder = ChangeMenu.mode != 0;
        values.Set("has_powder", has_powder);
        if (has_powder) {
            SetStandInPowder(values, "powder.", static_cast<u16>(ChangeStatusDataPt->money_signed), GetNowItemNum(ITEM_STAND_IN_POWDER, &ChangeStatusDataPt->item_pack), alpha);
            values.Set("powder.words", ui::node::ScreenStep([at = screen.PlaceOf("quick_change/powder/stand_in_powder/words")](ui::node::Canvas &, const ui::node::Color &) {
                           const int x = static_cast<int>(at.x);
                           const int y = static_cast<int>(at.y);
                           MenuTextureReload(CommonMenuMes1.tex_block);

                           if (GetMenuLangFlag() == LANG_JAPANESE) {
                               DrawMenuClsMes(&CommonMenuMes1, x, y);
                           } else {
                               CommonMenuMes1.line_pos[0].x = x;
                               CommonMenuMes1.line_pos[0].y = y + 10;
                               CommonMenuMes1.line_pos[1].x = x + 6;
                               CommonMenuMes1.line_pos[1].y = y + 30;
                               CommonMenuMes1.Step();
                               CommonMenuMes1.DrawMesWin();
                           }
                       }));
        }

        const bool has_hand = has_cursor && !has_message;
        values.Set("has_hand", has_hand);
        if (has_hand) {
            const ui::node::Vec2 hand = RingHand(screen.PlaceOf("quick_change/ring_hand"));
            int                  x = static_cast<int>(hand.x);
            int                  y = static_cast<int>(hand.y);

            if (x < -40 || x > 640 || y < -40 || y > 450) {
                x = 650;
                y = 450;
            }
            SetCursorHand(values, "cursor.hand.", x, y, 1, 0x40);
        }

        MenuTextureReload(CharaChangeTexBlock);
        DrawGameScreen(screen);
        setbilinear(1);
    }
}

int DngActItemModelReadStart(u_long128 *buffer) {
    std::array<char, 64> model_path{};
    std::array<char, 76> texture_path{};
    int                  size = 0;
    ITEM_PACK           *pack = &BtlMenuStatusPt->item_pack;

    if (pack == nullptr) {
        return 1;
    }

    u_long128 *model_buffer = MenuCalcBufAlignment(buffer);
    u_long128 *texture_buffer = MenuCalcBufAlignment(model_buffer + 0xFA1);
    StartReadBG();

    for (s16 &item_no : pack->quick_item_slot) {
        if (item_no >= ITEM_DUNGEON_START) {
            printf("mds = %p\n", static_cast<void *>(model_buffer));
            printf("img = %p\n", static_cast<void *>(texture_buffer));
            BtGetItemNamePath(model_path.data(), texture_path.data(), item_no);
            LoadFileBG(model_path.data(), model_buffer, &size);
            model_buffer += (((size >> 6) + 1) << 6) >> 4;
            LoadFileBG(texture_path.data(), texture_buffer, &size);
            texture_buffer += (((size >> 6) + 1) << 6) >> 4;
        }

        if (item_no < ITEM_DUNGEON_START) {
            item_no = -1;
        }
    }

    return 0;
}

int DngActItemModelBuild(int wait) {
    if (ReadBGSync() != 0) {
        if (wait != 0) {
            while (ReadBGSync() != 0) {
            }
        } else {
            ReadBG();
            return 0;
        }
    }

    ITEM_PACK *pack = &BtlMenuStatusPt->item_pack;
    int        items[3] = {pack->quick_item_slot[0], pack->quick_item_slot[1], pack->quick_item_slot[2]};
    int        read_index = 0;

    for (int i = 0; i < 3; i++) {
        if (items[i] < ITEM_DUNGEON_START) {
            continue;
        }

        BG_READ_INFO *model = GetReadBGFile(read_index * 2);
        BG_READ_INFO *texture = GetReadBGFile(read_index * 2 + 1);
        read_index++;

        if (model == nullptr || texture == nullptr) {
            continue;
        }

        if (activeItem.model[i + 1] != -1) {
            activeItem.models->DeleteModel(activeItem.model[i + 1]);
            activeItem.model[i + 1] = -1;
        }

        activeItem.model[i + 1] = activeItem.models->SetCashModel(items[i], reinterpret_cast<u_int *>(model->buffer), reinterpret_cast<u_int *>(texture->buffer), texture->size);
        activeItem.model[i + 5] = 0;
        activeItem.item[i + 1] = items[i];
    }

    return 1;
}

int DngActiveItemTextureCopy() {
    ITEM_PACK *pack = &UserStatus->item_pack;

    if (pack == nullptr) {
        return -1;
    }

    char source[] = "itemicon";

    for (int i = 0; i < 3; i++) {
        int item_no = pack->quick_item_slot[i];

        if (item_no >= ITEM_DUNGEON_START) {
            COM_ITEM_INFO *info = GetCommonItemInfo(item_no);

            char destination[] = "itempack";

            // A bag item with a picture never copies its cell (its number only stands in for the picture): none where the picture can't
            // be copied.
            if (info != nullptr && !CopyCustomIcon(item_no, destination, i * 32 + 32, 0) && item::CustomIconPicture(item_no).empty()) {
                int icon = info->icon_index;

                if (icon >= 0 && icon <= 256) {
                    int u = (icon % 8) * 32;
                    int v = (icon >> 3) * 32;
                    setItemToReserved(source, u, v, destination, i * 32 + 32, 0);
                }
            }
        }
    }

    return 1;
}

namespace {

/**
 * Frame image of the item view window.
 */
char item_view_frame_image[] __attribute__((section(".rodata"))) = "#frame_menuwep#640#" SCREEN_HEIGHT_STR "#4";

/**
 * Texture the debug item menu's text overlay draws its glyphs from.
 */
char debug_item_font_texture[] __attribute__((section(".rodata"))) = "dbgwork_menu";

} // namespace

int DngActiveWeaponTextureCopy() {
    int  chara = UserStatus->cur_chara;
    char source[] = "wepicon";
    int  default_no = GetDefaultWeaponNo(chara);
    s16  pos[3][2] = {
        {0,  0 },
        {0,  32},
        {32, 32}
    };
    // With no weapon equipped (a character not yet joined), their starting one's icon (HeldWeaponNo).
    s16 weapons[3] = {static_cast<s16>(HeldWeaponNo(chara)), static_cast<s16>(default_no + 1), static_cast<s16>(default_no)};

    for (int i = 0; i < 3; i++) {
        COM_ITEM_INFO *info = GetCommonItemInfo(weapons[i]);

        char destination[] = "itempack";

        if (info != nullptr && !CopyCustomIcon(weapons[i], destination, pos[i][0], pos[i][1])) {
            int icon = info->icon_index;
            int u = (icon % 8) * 32;
            int v = (icon >> 3) * 32;
            setItemToReserved(source, u, v, destination, pos[i][0], pos[i][1]);
        }
    }

    return 1;
}

s32 GetWeaponMsgNo(WEAPON_HAVE *weapon) {
    if (weapon == nullptr) {
        return 0;
    }

    const s16 item_no = weapon->item_no;

    if (item_no < ITEM_WEAPON_START) {
        return 0x3E7;
    }

    return GetCommonItemInfo(item_no)->msg + 0x64;
}

int GetWeaponMsgNo2(s32 item_no) {
    COM_ITEM_INFO *info = GetCommonItemInfo(item_no);

    if (info != nullptr) {
        return info->msg;
    }

    return 0;
}

int GetAtraTipNowHave(int tip_no, int georama_no) {
    int have = 0;

    if (tip_no < 0x28) {
        SV_EDIT_PARTS_INFO *plot_info = SaveData->GetEditPartsInfo(georama_no, tip_no);

        if (plot_info != nullptr && plot_info->obtained != 0) {
            have = 1;
        }
    } else {
        const s16 *elem = SaveData->GetElemData(georama_no);

        for (int i = 0; i < 0x80; i++) {
            if (elem[i] == tip_no - 0x28) {
                have = 1;
                break;
            }
        }

        if (have == 0) {
            for (int plot = 0; plot < 0x18; plot++) {
                SV_EDIT_PARTS_INFO *info = SaveData->GetEditPartsInfo(georama_no, plot);
                EDIT_PARTS_ATRA    *atra = GetEditAtraPartsData(georama_no, plot);

                for (int slot = 0; slot < 6; slot++) {
                    const int id = atra->elements[slot].id;

                    if (id >= 0 && id == tip_no - 0x28 && info->element_enabled[slot] != 0) {
                        have = 1;
                    }
                }
            }
        }
    }

    return have;
}

int GetDispVolumeForFloat(float volume) {
    const int whole = static_cast<int>(volume);
    int       shown = whole;

    if (volume - static_cast<float>(whole) > 0.0) {
        shown += 1;
    }

    return shown;
}

int InitItemPolygonView(int item_no, u_long128 *buffer) {
    std::array<char, 64> model_path{};
    std::array<char, 76> texture_path{};
    int                  size = 0;

    if (const item::Kind kind = item::KindOf(item_no); kind != item::Kind::Attachment && kind != item::Kind::Item) {
        return 0;
    }

    BtGetItemNamePath(model_path.data(), texture_path.data(), item_no);
    StartReadBG();
    MDebugItemPolyViewFlag = 0;
    buffer = MenuCalcBufAlignment(buffer);

    if (LoadFileBG(model_path.data(), buffer, &size) == 0) {
        return 1;
    }

    u_long128 *texture_buffer = MenuCalcBufAlignment(buffer + (size >> 4) + 1);

    if (LoadFileBG(texture_path.data(), texture_buffer, &size) == 0) {
        return 1;
    }

    ItemPolyView = nullptr;
    return 0;
}

// The debug item preview (EnterItemPolygonView) copies a whole four-float vector into each of
// these; the fourth float stays zero.

/** Rotation the debug item preview turns its model to. */
float menudebugrot[4] = {0.0f, 0.0f, 0.0f, 0.0f};

/** Scale the debug item preview draws its model at. */
float menudebugrscale[4] = {3.0f, 3.0f, 3.0f, 0.0f};

namespace {

/** Position the debug item preview draws its model at. */
float menudebugpos[4] = {4.0f, 0.0f, 0.0f, 1.0f};

/**
 * Buffer the item preview's model is read into.
 */
CDataAlloc2<1> MenuItemCashBuffer(-1);

/**
 * Sets up the item preview's model and textures once they have been read.
 */
int EnterItemPolygonView() {
    if (ReadBGSync() == 0 && polyreadflag == 0 && MDebugItemPolyViewFlag == 0) {
        LOADTEXTURE_INFO2 table[] = {
            {item_view_frame_image, 0, 0},
            {nullptr,               0, 0},
            {nullptr,               0, 0},
        };
        table[0].block_no = BtlMenuExReadBlock;
        table[1].block_no = BtlMenuExReadBlock;
        BG_READ_INFO *model = GetReadBGFile(0);
        BG_READ_INFO *texture = GetReadBGFile(1);
        table[1].name = reinterpret_cast<char *>(texture->buffer);
        TexManager.DeleteTextureBlock(BtlMenuExReadBlock);
        TexManager.CleanUpTextureList();
        TexManager.LoadTextureBlockEX(-1, table);

        if (model == nullptr) {
            return 0;
        }

        if (texture == nullptr) {
            return 0;
        }

        MenuItemCashBuffer.base = reinterpret_cast<u_char *>(texture->buffer + (texture->size >> 4) + 1);
        MenuItemCashBuffer.limit = 0x6080;
        MenuItemCashBuffer.Reset();
        MDebugItemPolyViewFlag = 1;
        ItemPolyView = reinterpret_cast<CFrame *>(LoadMDSFile(reinterpret_cast<u_int *>(model->buffer), &MenuItemCashBuffer, 0, nullptr, nullptr));
        constexpr std::array<float, 4> position = {4.0f, 0.0f, 0.0f, 1.0f};
        constexpr std::array<float, 4> rotation = {0.0f, 0.0f, 0.0f, 0.0f};
        constexpr std::array<float, 4> scale = {3.0f, 3.0f, 3.0f, 0.0f};
        std::ranges::copy(position, menudebugpos);
        std::ranges::copy(rotation, menudebugrot);
        std::ranges::copy(scale, menudebugrscale);
        return 1;
    }

    return 0;
}

/**
 * Turns and scales the item model under pad control, then draws it.
 */
void LocalDrawItemPolygonView() {
    if (MDebugItemPolyViewFlag != 0 && ItemPolyView != nullptr && polyreadflag != 0) {
        const float turn = GamePad.GetRXf();
        const float tilt = GamePad.GetRYf();
        menudebugrot[0] += tilt / 32.0f;
        menudebugrot[1] += turn / 32.0f;

        for (int i = 0; i < 3; i++) {
            if (menudebugrot[i] < -PI) {
                menudebugrot[i] += TWO_PI;
            }

            if (menudebugrot[i] > PI) {
                menudebugrot[i] -= TWO_PI;
            }
        }

        if (GamePad.Down2(PAD_CIRCLE)) {
            MDebugItemPolyViewFlag = 0;
        }

        if (GamePad.On2(PAD_TRIANGLE)) {
            for (int i = 0; i < 3; i++) {
                if (menudebugrscale[i] <= 5.0f) {
                    menudebugrscale[i] += 0.1f;
                }
            }
        }

        if (GamePad.On2(PAD_SQUARE)) {
            for (int i = 0; i < 3; i++) {
                if (0.1f < menudebugrscale[i]) {
                    menudebugrscale[i] -= 0.1f;
                }
            }
        }

        ItemPolyView->SetRotation(menudebugrot[0], menudebugrot[1], menudebugrot[2]);
        ItemPolyView->SetScale(menudebugrscale);
        ItemPolyView->SetPosition(menudebugpos);
        MGDraw(ItemPolyView);
    }
}

/**
 * Debug text the dungeon menus print their item data into.
 */
CDebugFont MenuDbgMsg;

/** State of the debug item menu. */
ITEM_AUTO_GET ItemAutoGet;

/**
 * Maps a debug item selection to its spreadsheet item number.
 */
int ConvDebugSelectToExcelListNo(int selection) {
    int item_no = selection + 0x81;

    // Retail ruled out the numbers above the Scorpion (352) and below Super Steve (312), a range with
    // none in it, so every selection passes, as here.
    if ((selection >= 0xF8) && (selection < 0x120)) {
        item_no = selection - 0xA7;
    }

    return item_no;
}

} // namespace

void DrawItemPolygonView() {
    MenuTextureReload(BtlMenuExReadBlock);
    MenuPolygonDraw(0x80, LocalDrawItemPolygonView);
}

void InitDebugItemGet() {
    ItemAutoGet.selection = 0x6A;
    ItemAutoGet.page = ItemAutoGet.selection >> 6;
    ItemAutoGet.show_model = 0;
    MenuDbgMsg.length = 0;
    MenuDbgMsg.texture_name = debug_item_font_texture;
    MenuDbgMsg.x = 0x15E;
    MenuDbgMsg.y = 0x50;
    MenuDbgMsg.width = 0x100;
    MenuDbgMsg.height = 0xE0;
    MenuDbgMsg.alpha = 0x60;
}

int DebugItemGetKey() {
    int       result = 0;
    const int selection = ItemAutoGet.selection;
    const int page = ItemAutoGet.page;

    if (GamePad.Down(PAD_UP)) {
        ItemAutoGet.selection -= 8;
    }

    if (GamePad.Down(PAD_DOWN)) {
        ItemAutoGet.selection += 8;
    }

    if (GamePad.Down(PAD_RIGHT)) {
        ItemAutoGet.selection += 1;
    }

    if (GamePad.Down(PAD_LEFT)) {
        ItemAutoGet.selection -= 1;
    }

    if (GamePad.Down(PAD_SELECT)) {
        if (ItemAutoGet.show_model) {
            ItemAutoGet.show_model = 0;
        } else {
            ItemAutoGet.show_model = 1;
        }

        polyreadflag = InitItemPolygonView(ConvDebugSelectToExcelListNo(ItemAutoGet.selection), BtlMenuReadBuf);
    }

    if (GamePad.Down(PAD_L2 | PAD_L1)) {
        ItemAutoGet.selection -= 0x40;
    }

    if (GamePad.Down(PAD_R2 | PAD_R1)) {
        ItemAutoGet.selection += 0x40;
    }

    if (ItemAutoGet.selection < 0) {
        ItemAutoGet.selection += 0x140;
    }

    if (ItemAutoGet.selection > 0x13F) {
        ItemAutoGet.selection -= 0x140;
    }

    ItemAutoGet.page = ItemAutoGet.selection >> 6;

    if (selection != ItemAutoGet.selection || page != ItemAutoGet.page) {
        ComMenuSePlay(MENU_SOUND_CURSOR);
    }

    if (GamePad.Down(PAD_CROSS)) {
        ComMenuSePlay(MENU_SOUND_CONFIRM);
        const int count = rand() % 3 + 1;
        BtlMenuStatusPt->GetItem(ConvDebugSelectToExcelListNo(ItemAutoGet.selection), count);
    }

    if (GamePad.Down(PAD_CIRCLE)) {
        result = -1;
        CommonMenuMes2.mes_made = result;
        ComMenuSePlay(MENU_SOUND_REFUSE);
    }

    if (GamePad.Down2(PAD_CROSS)) {
        for (int item_no = ITEM_WEAPON_START; item_no < ITEM_WEAPON_END; item_no++) {
            WEAPON_DATA *data = GetWeaponData(item_no);

            if (data != nullptr && data->flags != 0 && data->flags != 1) {
                BtlMenuStatusPt->GetItem(item_no, 0);
            }
        }

        ComMenuSePlay(MENU_SOUND_CONFIRM);
    }

    return result;
}

void DebugItemGetDraw() {
    CTexture *sheets[5] = {ItemIcon, ItemIcon, WepIcon, WepIcon, WepIcon};
    int       sheet_y[5] = {0, 0x100, 0, 0x100, 0x200};
    CTexture *sheet = sheets[ItemAutoGet.page];
    int       y = sheet_y[ItemAutoGet.page];
    int       height = 0x100;

    if (ItemAutoGet.page == 4) {
        height = 0x80;
    }

    if (sheet != nullptr) {
        MenuTextureReload(sheet->block);
    }

    MGFillBox(CRect_i_(0x460, 0x280, 0x1000, 0x800), 0, 0, 0, 0x60);
    DrawMenu2DSprite(sheet, CRect_i_(0x46, 0x50, 0x100, height), CRect_i_(0, y, 0x100, height), 0x80);
    int item_no = ConvDebugSelectToExcelListNo(ItemAutoGet.selection);

    if (ItemAutoGet.show_model) {
        DrawItemDataView(item_no);
    }

    int cell = ItemAutoGet.selection - ItemAutoGet.page * 64;
    DrawMenuObjectVibe((cell % 8) * 32 + 0x2E, (cell / 8) * 32 + 0x50, 1, 0x40);
    COM_ITEM_INFO *info = GetCommonItemInfo(item_no);

    if (info != nullptr) {
        int message = info->msg + 500;

        if (CommonMenuMes2.mes_made != message) {
            CommonMenuMes2.MakeMesWin(message);
        }
    }
}

namespace {

void DrawItemDataView(int item_no) {
    int block = 0;

    switch (BtlMenuMode) {
        case BATTLE_MENU_MODE_DUNGEON:
            block = 0xC;
            break;
        case BATTLE_MENU_MODE_TOWN:
            block = 0x1F;
            break;
        default:
            break;
    }

    MenuTextureReload(block);

    if (0 <= item_no && item_no < ITEM_ATTACH_START) {
        return;
    }

    if (MDebugItemPolyViewFlag == 0) {
        const std::string lines = std::format("-----ItemData View-----\nItemNo   :{}\ntype:    :\n", item_no);
        const std::size_t room = std::size(MenuDbgMsg.text) - 1 - static_cast<std::size_t>(MenuDbgMsg.length);
        const std::size_t count = std::min(lines.size(), room);
        std::ranges::copy_n(lines.begin(), static_cast<std::ptrdiff_t>(count), &MenuDbgMsg.text[MenuDbgMsg.length]);
        MenuDbgMsg.length += static_cast<int>(count);
        MenuDbgMsg.text[MenuDbgMsg.length] = '\0';
    }

    if (GamePad.Down(PAD_TRIANGLE)) {
        polyreadflag = InitItemPolygonView(ConvDebugSelectToExcelListNo(ItemAutoGet.selection), BtlMenuReadBuf);
    }

    if (polyreadflag == 0) {
        polyreadflag = EnterItemPolygonView();
    }

    if (polyreadflag != 0) {
        DrawItemPolygonView();
    }
}

} // namespace

} // namespace dc::game
