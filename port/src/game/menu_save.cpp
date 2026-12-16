#include "menu_save.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <print>
#include <system_error>
#include <utility>

#include "battle_globals.hpp"
#include "camera.hpp"
#include "clsmes.hpp"
#include "dataread.hpp"
#include "dun/gameloop.hpp"
#include "editatra.hpp"
#include "fishing/host.hpp"
#include "gamepad.hpp"
#include "item/host.hpp"
#include "itemdata.hpp"
#include "localize/localize.hpp"
#include "mainitemmodel.hpp"
#include "memcard.hpp"
#include "memorycardaccess.hpp"
#include "menu_draw.hpp"
#include "menu_tree.hpp"
#include "menu_inventory.hpp"
#include "menuetc.hpp"
#include "menuitemstep.hpp"
#include "mglib.hpp"
#include "platform/input.hpp"
#include "quest/host.hpp"
#include "rect.hpp"
#include "save/save_slots.hpp"
#include "savedata.hpp"
#include "snd.hpp"
#include "text/gametext.hpp"
#include "texture.hpp"
#include "ui/framework/widgets.hpp"
#include "ui/node/render_canvas.hpp"
#include "ui/node/retail.hpp"
#include "ui/node/widgets.hpp"
#include "ui/menu_pointer.hpp"
#include "userstatus.hpp"

namespace dc::game {

using namespace dc::localize;
using namespace dc::quest;
using namespace dc::save;
using namespace dc::text;
using namespace dc::ui;

SAVE_MENU_STATE SaveMenu;
CTexture       *SaveMenuMojiTextbl[4];

/** State of the event item selection menu. */
MINI_MENU_INFO MiniMenu;

/**
 * Checks the memory card before a save and picks the save menu's next step.
 */
int SaveMenuKeySaveCheck() {
    MC_CARD_INFO *card = &McAccess.card[McAccess.port];

    if (McCheckMCPs2(card) == 0) {
        SaveMenu.key_no = SAVE_KEY_ALERT;
        SaveMenu.alert_no = SAVE_ALERT_NO_CARD;
        return 1;
    }

    if ((card->result < 0) || (card->format_change != 0)) {
        SaveMenu.key_no = SAVE_KEY_ALERT;
        SaveMenu.alert_no = SAVE_ALERT_CARD_ERROR;
        return 1;
    }

    if (card->formatted == 0) {
        SaveMenu.key_no = SAVE_KEY_FORMAT;
        McAccess.SetFuncNo(MC_OPERATION_SEARCH_TYPE);
        return 1;
    }

    if (card->dir_exists == 0) {
        SaveMenu.key_no = SAVE_KEY_NEW_DIR_SELECT;
        return 1;
    }

    if (McAccess.CheckFileNo(SaveMenu.file_no) != 0) {
        SaveMenu.key_no = SAVE_KEY_SAVE_DECIDE;
    } else {
        McAccess.SetFuncNo(MC_OPERATION_SEARCH_TYPE);
        SaveMenu.key_no = SAVE_KEY_SAVE;
    }

    return 1;
}

/**
 * Handles the save menu's prompt to confirm a save.
 */
int SaveMenuKeySaveDecide() {
    if (GamePad.Down(PAD_CROSS) != 0) {
        McAccess.SetFuncNo(MC_OPERATION_SEARCH_TYPE);
        int file_no = SaveMenu.file_no;
        McAccess.file_no = file_no;
        static_cast<s32 *>(SaveData->GetConfigData())[17] = file_no;
        SaveMenu.key_no = SAVE_KEY_SAVE;
        ComMenuSePlay(MENU_SOUND_CONFIRM);
        return 1;
    }

    if (GamePad.Down(PAD_CIRCLE) != 0) {
        SaveMenu.key_no = SAVE_KEY_FILE_SELECT;
        ComMenuSePlay(MENU_SOUND_REFUSE);
        SaveMenu.step_time = 0;
        return 1;
    }

    return 1;
}

/**
 * Steps the save menu while the game is written to the memory card.
 */
int SaveMenuKeySave() {
    MC_CARD_INFO *card = &McAccess.card[McAccess.port];

    if (McCheckMCPs2(card) == 0) {
        SaveMenu.key_no = SAVE_KEY_ALERT;
        SaveMenu.alert_no = SAVE_ALERT_NO_CARD;
        return 1;
    }

    if (card->result < 0) {
        SaveMenu.key_no = SAVE_KEY_ALERT;
        SaveMenu.alert_no = SAVE_ALERT_CARD_ERROR;
        return 1;
    }

    if ((card->free_size < 0x50) && (McAccess.CheckFileNo(SaveMenu.file_no) == 0)) {
        SaveMenu.key_no = SAVE_KEY_ALERT;
        SaveMenu.alert_no = SAVE_ALERT_NO_SPACE_FILE;
        return 1;
    }

    McAccess.SetFuncNo(MC_OPERATION_SAVE);
    McAccess.file_no = SaveMenu.file_no;
    SaveMenu.key_no = SAVE_KEY_END_SAVE;
    return 1;
}

/**
 * Waits for a button press once a save has finished.
 */
int SaveMenuKeyEndSave() {
    if ((GamePad.Down(PAD_CROSS) != 0) || (GamePad.Down(PAD_CIRCLE) != 0)) {
        McAccess.SetFuncNo(MC_OPERATION_IDLE);
        SaveMenu.key_no = SAVE_KEY_FILE_SELECT;
    }

    return 1;
}

namespace {

/**
 * Confirms loading the selected save file and advances the menu state.
 */
[[maybe_unused]] int SaveMenuKeyLoadDecide() {
    if (GamePad.Down(PAD_CROSS) != 0) {
        int file_no = SaveMenu.file_no;

        SAVEDATA_INFO *file_info = &McAccess.file_info[file_no];

        if (file_info->state != 0) {
            McAccess.SetFuncNo(MC_OPERATION_SEARCH_TYPE);
            McAccess.file_no = SaveMenu.file_no;
            SaveMenu.key_no = SAVE_KEY_LOAD;
            ComMenuSePlay(MENU_SOUND_CONFIRM);
        } else {
            ComMenuSePlay(MENU_SOUND_REFUSE);
        }

        return 1;
    }

    if (GamePad.Down(PAD_CIRCLE) != 0) {
        SaveMenu.key_no = SAVE_KEY_FILE_SELECT;
        ComMenuSePlay(MENU_SOUND_REFUSE);
        return 1;
    }

    return 1;
}

} // namespace

/**
 * Steps the save menu while a save is read from the memory card.
 */
int SaveMenuKeyLoad() {
    MC_CARD_INFO *card = &McAccess.card[McAccess.port];

    if (McCheckMCPs2(card) == 0) {
        SaveMenu.key_no = SAVE_KEY_ALERT;
        SaveMenu.alert_no = SAVE_ALERT_NO_CARD;
        return 1;
    }

    if (card->result < 0) {
        SaveMenu.key_no = SAVE_KEY_ALERT;
        SaveMenu.alert_no = SAVE_ALERT_CARD_ERROR;
        return 1;
    }

    McAccess.SetFuncNo(MC_OPERATION_LOAD);
    McAccess.file_no = SaveMenu.file_no;
    SaveMenu.key_no = SAVE_KEY_FILE_SELECT;
    return 1;
}

/**
 * Waits for a button press while the save menu shows an alert.
 */
int SaveMenuKeyArart() {
    if (SaveMenu.alert_no != SAVE_ALERT_NONE && GamePad.Down(PAD_CIRCLE | PAD_CROSS) != 0) {
        SaveMenu.key_no = SAVE_KEY_MC_SELECT;
        SaveMenu.file_no = McAccess.port;
        ComMenuSePlay(MENU_SOUND_REFUSE);
    }

    return 1;
}

/**
 * Handles the save menu's prompt to create new save data.
 */
int SaveMenuKeyNewDirSelect() {
    if (GamePad.Down(PAD_CROSS) != 0) {
        McAccess.SetFuncNo(MC_OPERATION_SEARCH_TYPE);
        SaveMenu.key_no = SAVE_KEY_NEW_DIR;
        ComMenuSePlay(MENU_SOUND_CONFIRM);
        return 1;
    }

    if (GamePad.Down(PAD_CIRCLE) != 0) {
        SaveMenu.key_no = SAVE_KEY_MC_SELECT;
        SaveMenu.file_no = McAccess.port;
        SaveMenu.step_time = 0;
        ComMenuSePlay(MENU_SOUND_REFUSE);
        return 1;
    }

    return 1;
}

/**
 * Steps the save menu while new save data is created on the memory card.
 */
int SaveMenuKeyNewDir() {
    MC_CARD_INFO *card = &McAccess.card[McAccess.port];

    if (McCheckMCPs2(card) == 0) {
        SaveMenu.key_no = SAVE_KEY_ALERT;
        SaveMenu.alert_no = SAVE_ALERT_NO_CARD;
        return 1;
    }

    if ((card->result < 0) || (card->formatted == 0)) {
        SaveMenu.key_no = SAVE_KEY_ALERT;
        SaveMenu.alert_no = SAVE_ALERT_CARD_ERROR;
        return 1;
    }

    if (card->free_size < 0x190) {
        SaveMenu.key_no = SAVE_KEY_ALERT;
        SaveMenu.alert_no = SAVE_ALERT_NO_SPACE_DIR;
        return 1;
    }

    McAccess.SetFuncNo(MC_OPERATION_MAKE_DIR);
    SaveMenu.key_no = SAVE_KEY_SAVE;
    return 1;
}

/**
 * Handles the save menu's memory card format step.
 */
int SaveMenuKeyFormat() {
    MC_CARD_INFO *card = &McAccess.card[McAccess.port];

    if (McCheckMCPs2(card) == 0) {
        SaveMenu.key_no = SAVE_KEY_ALERT;
        SaveMenu.alert_no = SAVE_ALERT_NO_CARD;
        return 1;
    }

    if (card->result < 0) {
        SaveMenu.key_no = SAVE_KEY_ALERT;
        SaveMenu.alert_no = SAVE_ALERT_CARD_ERROR;
        return 1;
    }

    if (GamePad.Down(PAD_CROSS) != 0) {
        McAccess.SetFuncNo(MC_OPERATION_FORMAT);
        SaveMenu.key_no = SAVE_KEY_NEW_DIR;
        ComMenuSePlay(MENU_SOUND_CONFIRM);
        return 1;
    }

    if (GamePad.Down(PAD_CIRCLE) != 0) {
        SaveMenu.key_no = SAVE_KEY_MC_SELECT;
        SaveMenu.file_no = McAccess.port;
        ComMenuSePlay(MENU_SOUND_REFUSE);
        return 1;
    }

    return 1;
}

/**
 * Handles the menu response after checking an unformatted memory card.
 */
int SaveMenuKeyUnFormat() {
    MC_CARD_INFO *card = &McAccess.card[McAccess.port];

    if (card->formatted != 0) {
        McAccess.SetFuncNo(MC_OPERATION_UNFORMAT);
    } else {
        SaveMenu.key_no = SAVE_KEY_MC_SELECT;
        SaveMenu.file_no = McAccess.port;
    }

    return 1;
}

/**
 * Waits for a button press when the save data is of a different version.
 */
int SaveMenuKeyDifVersion() {
    if (GamePad.Down(PAD_TRIANGLE | PAD_CIRCLE | PAD_CROSS | PAD_SQUARE) != 0) {
        McAccess.SetFuncNo(MC_OPERATION_DELETE);
    }

    return 1;
}

/**
 * Steps the delete choice of the save menu.
 */
s32 SaveMenuKeyDelete() {
    return 1;
}

/**
 * Steps the copy choice of the save menu.
 */
s32 SaveMenuKeyCopy() {
    return 1;
}

/**
 * Handles key input on the save menu offered after the ending.
 */
int SaveMenuKeyAfterEnding() {
    if (GamePad.Down(PAD_CROSS) != 0) {
        SaveMenu.key_no = SAVE_KEY_MC_SELECT;
    } else if (GamePad.Down(PAD_CIRCLE) != 0) {
        SaveMenu.key_no = SAVE_KEY_FADE_OUT;
        ExitSaveSelect();
    }

    return 1;
}

/**
 * Handles the prompt to confirm a save after the ending.
 */
int SaveMenuKeySaveDecideEnding() {
    if (GamePad.Down(PAD_CROSS) != 0) {
        SaveMenu.key_no = SAVE_KEY_SAVE_ENDING;
    } else if (GamePad.Down(PAD_CIRCLE) != 0) {
        SaveMenu.key_no = SAVE_KEY_FADE_OUT;
        ExitSaveSelect();
    }

    return 1;
}

namespace {

/**
 * Steps the save menu while saving after the ending.
 */
[[maybe_unused]] int SaveMenuKeySaveEnding() {
    SaveMenu.key_no = SAVE_KEY_END_SAVE_ENDING;
    McAccess.SetFuncNo(MC_OPERATION_SAVE_CONFIG);
    return 1;
}

/**
 * Waits for a button press once the save after the ending has finished.
 */
[[maybe_unused]] int SaveMenuKeyEndSaveEnding() {
    if (GamePad.Down(PAD_CROSS) != 0) {
        SaveMenu.key_no = SAVE_KEY_MC_SELECT;
        McAccess.SetFuncNo(MC_OPERATION_IDLE);
    }

    return 1;
}

/**
 * Message numbers of allmenu.mes that the save screens show.
 */
enum class SaveMenuMessage : int {
    NONE = 0,
    WANT_TO_SAVE = 260,  /**< "Want to save?" */
    SAVED = 262,         /**< "Saving completed." */
    REPLACE = 264,       /**< "Data exist on file N. Replace it?" */
    SAVE_FAILED = 266,   /**< "Saving failed." */
    WANT_TO_LOAD = 270,  /**< "Want to load?" */
    LOAD_FAILED = 274,   /**< "Loading failed." */
    FORMAT_FAILED = 282, /**< "Formatting failed." */
    DELETE = 290,        /**< "Delete file?" */
    COPY = 292,          /**< "Want to copy file?" */
    OTHER_VERSION = 299, /**< "Data not loaded due to change in data format. Deleting No. N data." */
};

SaveMenuMessage SaveMenuMessageFor() {
    if (McAccess.GetFuncNo() != MC_OPERATION_IDLE) {
        return SaveMenuMessage::NONE;
    }

    switch (SaveMenu.key_no) {
        case SAVE_KEY_SAVE_DECIDE:
            return SaveMenuMessage::REPLACE;
        case SAVE_KEY_LOAD_DECIDE:
            return SaveMenuMessage::WANT_TO_LOAD;
        case SAVE_KEY_ALERT:
            switch (SaveMenu.alert_no) {
                case SAVE_ALERT_NONE:
                case SAVE_ALERT_UNK_3:
                case SAVE_ALERT_UNK_4:
                case SAVE_ALERT_UNK_5:
                    return SaveMenuMessage::NONE;
                case SAVE_ALERT_FORMAT_FAILED:
                    return SaveMenuMessage::FORMAT_FAILED;
                case SAVE_ALERT_SAVE_FAILED:
                    return SaveMenuMessage::SAVE_FAILED;
                case SAVE_ALERT_LOAD_FAILED:
                    return SaveMenuMessage::LOAD_FAILED;
                default:
                    return SaveMenu.access_kind == SAVE_ACCESS_LOAD ? SaveMenuMessage::LOAD_FAILED : SaveMenuMessage::SAVE_FAILED;
            }
        case SAVE_KEY_DELETE:
            return SaveMenuMessage::DELETE;
        case SAVE_KEY_COPY:
            return SaveMenuMessage::COPY;
        case SAVE_KEY_DIF_VERSION:
            return SaveMenuMessage::OTHER_VERSION;
        case SAVE_KEY_AFTER_ENDING:
            return SaveMenuMessage::WANT_TO_SAVE;
        case SAVE_KEY_END_SAVE:
        case SAVE_KEY_END_SAVE_ENDING:
            return SaveMenuMessage::SAVED;
        default:
            return SaveMenuMessage::NONE;
    }
}

} // namespace

// Message number for the save screens, with no message that names the memory card. Card
// operations finish within the frame after the one that starts them and show nothing; the save
// after the ending asks "Want to save?"; alerts only a card raised report a failed save or load.
int GetSaveMenuMsgNo() {
    return static_cast<int>(SaveMenuMessageFor());
}

int SaveMenuTextureEnter() {
    ReadBG();

    if (ReadBGSync() != 0) {
        return 0;
    }

    LOADTEXTURE_INFO2 tex[3] = {
        {"#frame_image_save#640#" SCREEN_HEIGHT_STR "#4", 0, 0},
        {nullptr,                                         0, 0},
        {nullptr,                                         0, 0}
    };

    tex[0].block_no = SaveMenu.block_no;
    tex[1].block_no = SaveMenu.block_no;
    BG_READ_INFO *bg = GetReadBGFile(0);
    u_int        *pack = GetPackFile(reinterpret_cast<u_int *>(bg->buffer), "saveimg.img", nullptr);
    tex[1].name = reinterpret_cast<char *>(pack);
    TexManager.DeleteTextureBlock(SaveMenu.block_no);
    TexManager.CleanUpTextureList();
    TexManager.LoadTextureBlockEX(-1, tex);
    SaveBoard = TexManager.GetTexture("save", -1);

    char *moji_names[4] = {"alphabet", "kata", "hira", "alphabet"};

    for (int i = 0; i < 4; i++) {
        SaveMenuMojiTextbl[i] = TexManager.GetTexture(moji_names[i], -1);
    }

    if (SaveMenu.mode == SAVE_MENU_MODE_ENDING || SaveMenu.mode == SAVE_MENU_MODE_LOAD) {
        InitMenuMesSet(MENU_MES_SET_ALLMENU, reinterpret_cast<short *>(GetPackFile(reinterpret_cast<u_int *>(bg->buffer), "allmenu.mes", nullptr)));
    }

    CommonMenuMes2.stay_frame = true;
    CommonMenuMes2.value_show = true;
    CommonMenuMes2.value_signed = false;
    CommonMenuMes2.cursor_lit = true;

    char        *save_buffer = reinterpret_cast<char *>(pack) + bg->size;
    MC_ICON_DATA icon = {
        {"dkicon.ico",   nullptr, 0},
        {"dkicon_c.ico", nullptr, 0},
        {"dkicon_d.ico", nullptr, 0}
    };

    for (MC_ICON_FILE *file : std::array{&icon.view, &icon.copy, &icon.del}) {
        file->data = reinterpret_cast<char *>(GetPackFile(reinterpret_cast<u_int *>(bg->buffer), file->name, &file->size));
    }

    McAccess.SetBuff(save_buffer);
    McAccess.SetIconData(&icon);
    McAccess.MakeMcIconSysInfo();
    return 1;
}

int SaveMenuEffectFadeOut() {
    if (SaveMenu.key_no == SAVE_KEY_FADE_OUT) {
        return 1;
    }

    return 0;
}

namespace {

/**
 * Fades the save board toward the top and bottom of the screen: the alpha at
 * screen row y, ramping over the 0x80 rows nearest each edge.
 */
int SaveBoardEdgeAlpha(int y, int alpha) {
    if ((0 <= y) && (y < 0x81)) {
        return (y * alpha) >> 7;
    }

    if ((y > 0x80) && (y < SCREEN_HEIGHT - 0x7F)) {
        return (alpha * 0x80) >> 7;
    }

    if ((y > SCREEN_HEIGHT - 0x80) && (y < SCREEN_HEIGHT + 1)) {
        return ((SCREEN_HEIGHT - y) * alpha) >> 7;
    }

    return 0;
}

/**
 * Computes the save board's alpha ramp at a position and at that position
 * offset by the second argument.
 */
void GetSaveBoardAlphaInfo(int x, int width, int &start_alpha, int &end_alpha, int alpha) {
    start_alpha = SaveBoardEdgeAlpha(x, alpha);
    end_alpha = SaveBoardEdgeAlpha(x + width, alpha);
}

constexpr RECT number_rect = {.x = 0x88, .y = 0xCA, .width = 0xC, .height = 0x10};

// How much of a piece at a row of the screen, `height` rows of the board's tall, shows along its top and bottom edges.
ui::node::Vec2 SaveBoardFade(int y, int height, int alpha) {
    int top = 0;
    int bottom = 0;
    GetSaveBoardAlphaInfo(y, height, top, bottom, alpha);
    return {MenuAlpha(top), MenuAlpha(bottom)};
}

// The values of a number's digits, `over` their list's name in a screen's: right to left, the last ending at their parent's left, whose row on the
// screen is y, each kept on the screen as MenuTextureClip keeps it.
void SetSaveDigits(ui::node::ScreenValues &values, const std::string &over, int number, int y, ui::node::Vec2 fade) {
    const int count = std::min(GetNumberKeta(number), 6);
    int       right = 0;
    values.Set(over, static_cast<double>(count));
    for (int i = 0; i < count; i++, number /= 10) {
        const std::string digit = std::format("{}.{}.", over, i);
        int               clip_y = y;
        int               src_y = number_rect.y;
        int               height = number_rect.height;
        right -= number_rect.width - 1;
        MenuTextureClip(clip_y, src_y, height, 0, SCREEN_HEIGHT);
        values.Set(digit + "place", ui::node::Rect2{static_cast<float>(right), static_cast<float>(clip_y - y), static_cast<float>(number_rect.width), static_cast<float>(height - 1)});
        values.Set(digit + "cell", ui::node::Rect2{static_cast<float>(number_rect.x + number_rect.width * (number % 10)), static_cast<float>(src_y),
                                                   static_cast<float>(number_rect.width), static_cast<float>(height)});
        values.Set(digit + "fade", fade);
    }
}

} // namespace

// The autosave's board is labelled in place of a number, and a save naming items no loaded pack
// provides has a "!" after its number.
void SetSaveBoard(ui::node::ScreenValues &values, const std::string &under, const SAVEDATA_INFO &info, int y, int alpha) {
    const auto fade = [y, alpha](int row, int height) { return SaveBoardFade(y + row, height, alpha); };
    values.Set(under + "plate", fade(0, 0x88));

    int file_x = 0x54;
#ifdef PAL
    constexpr s8 number_shift[] = {0, 0, 0, 10, 0, 4, 13};
    file_x += number_shift[GetMenuLangFlag()];
#endif
    const ui::node::Vec2 file = fade(0, 0x10);
    const bool           is_auto = info.file_no <= 0;
    if (!is_auto) {
        // A single digit centred where two fill the tab (the owner's, 2026-12-12): retail's right edge left a gap after "FILE" for files 1 to
        // 9. Wider numbers (the port's further files reach three digits) keep retail's right edge, inside the tab.
        const int step = number_rect.width - 1;
        file_x += (std::min(GetNumberKeta(info.file_no), 2) - 2) * step / 2;
        SetSaveDigits(values, under + "digits", info.file_no, y + 8, file);
    } else {
        values.Set(under + "digits", 0.0);
        values.Set(under + "auto", LocalizeText("save.autosave", "Auto"));
    }
    values.Set(under + "is_auto", is_auto);
    // Its text given only where it shows: laying one out draws on the game's random numbers.
    const bool is_missing = std::ranges::contains(SaveSlots.missing, info.file_no);
    values.Set(under + "is_missing", is_missing);
    values.Set(under + "missing", std::string(is_missing ? "!" : ""));
    values.Set(under + "file", ui::node::Vec2{static_cast<float>(file_x), 8.0f});
    values.Set(under + "words", static_cast<double>(file.x));

    // The name's letters, each over its shadow, from the name sheets SaveMenuTextureEnter loads.
    static constexpr std::array<const char *, 4> kNameSheets = {"alphabet", "kata", "hira", "alphabet"};
    const ui::node::Vec2                         name_fade = fade(0, 0x16);
    int                                          letters = 0;
    for (const SaveBoardNameCell &cell : SaveBoardNameCells(0, 0, reinterpret_cast<const s16 *>(info.name))) {
        const std::string letter = std::format("{}letters.{}.", under, letters++);
        values.Set(letter + "place", ui::node::Vec2{static_cast<float>(cell.x), static_cast<float>(cell.y)});
        values.Set(letter + "sheet", ui::node::MenuPicture(kNameSheets[static_cast<std::size_t>(cell.sheet)]));
        values.Set(letter + "cell", ui::node::Rect2{static_cast<float>(cell.cell_x), static_cast<float>(cell.cell_y), 22.0f, 23.0f});
        values.Set(letter + "fade", name_fade);
    }
    values.Set(under + "letters", static_cast<double>(letters));

    // Play time, as hours, minutes and seconds.
    int frames = info.play_time;

    if (frames >= 0x1499700) {
        frames = 0x14996C4;
    }

    frames /= 60;
    const int hours = frames / 3600;
    const int minutes = (frames / 60 - hours * 60) % 60;
    for (const auto &[part, value] : {std::pair{"hours", hours}, std::pair{"minutes", minutes}, std::pair{"seconds", frames % 60}}) {
        values.Set(std::format("{}{}_tens", under, part), static_cast<double>(value / 10));
        values.Set(std::format("{}{}", under, part), static_cast<double>(value % 10));
    }
    values.Set(under + "time", fade(0x36, 0x12));

    SetSaveDigits(values, under + "quests", info.quest_total, y + 0x52, fade(0x52, 0x12));

    // Row of each map's name on the board texture; a map from 14 on is in the second block.
    const int                            map = info.map_no;
    static constexpr std::array<s16, 62> map_name = {
        0,
        1,
        2,
        3,
        6,
        0,
        0,
        0,
        0,
        0,
        0,
        1,
        1,
        1,
        9,
        9,
        9,
        9,
        9,
        2,
        2,
        4,
        10,
        4,
        13,
        13,
        13,
        10,
        9,
        4,
        4,
        4,
        4,
        1,
        10,
        12,
        10,
        5,
        13,
        12,
        13,
        4,
        10,
        2,
        2,
        2,
        13,
        4,
        13,
        13,
        13,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        14,
        14,
    };
    const bool has_town = map >= 0 && std::cmp_less(map, map_name.size());
    values.Set(under + "has_town", has_town);
    if (has_town) {
        const int  name_index = map_name[map];
        const bool second_block = name_index >= 0xE;
        const int  block_index = second_block ? name_index - 0xE : name_index;
        values.Set(under + "town_cell", ui::node::Rect2{static_cast<float>((block_index / 7) * 0x88),
                                                        static_cast<float>((block_index % 7) * 0x14 + (second_block ? 0x144 : 0xB8)), 136.0f, 20.0f});
        values.Set(under + "town", fade(0x63, 0x14));
    }

    // A face for each member of the party, three to a row.
    const int upper = std::clamp<int>(info.party_size, 0, 3);
    const int lower = std::clamp<int>(info.party_size - 3, 0, 3);
    values.Set(under + "upper", static_cast<double>(upper));
    values.Set(under + "lower", static_cast<double>(lower));
    for (int i = 0; i < upper + lower; i++) {
        const std::string face = std::format("{}{}.{}.", under, i < 3 ? "upper" : "lower", i % 3);
        values.Set(face + "member", static_cast<double>(i));
        values.Set(face + "fade", fade(i < 3 ? 0x1A : 0x4E, 0x30));
    }
}

// An empty slot's board: its frame and "New file", always at full alpha within the screen's edges, as retail drew it.
void SetNewFileBoard(ui::node::ScreenValues &values, const std::string &under, int y) {
    const auto fade = [y](int row, int height) { return SaveBoardFade(y + row, height, 0x80); };
    values.Set(under + "top", fade(0, 0x10));
    values.Set(under + "bottom", fade(0x78, 0x10));
    values.Set(under + "sides", fade(0x10, 0x68));
    values.Set(under + "words", fade(0x35, 0x1E));
    static constexpr std::array<float, 7> kWords = {64, 64, 64, 64, 38, 64, 64};
    values.Set(under + "words_place", ui::node::Vec2{192.0f - kWords[static_cast<std::size_t>(GetMenuLangFlag())], 53.0f});
}

// Data exists once state.json or a save folder does.
int InitExistData() {
    if (McAccess.InitForMC() != 0) {
        return 0;
    }

    McAccess.port = 0;
    McAccess.LoadSysConfig();
    std::error_code error;
    return static_cast<int>(std::filesystem::exists(SaveStatePath(), error) || !SaveSlotFiles().empty());
}

int SaveEnableCheck() {
    if (McAccess.InitForMC() != 0) {
        return SAVE_ENABLE_NO_CARD;
    }

    int found = 0;
    int free_size = 0;

    for (int port = 0; port < 2; port++) {
        McAccess.port = port;
        McAccess.SetFuncNo(MC_OPERATION_SEARCH_TYPE);

        int result = 0;

        do {
            result = McAccess.Step();
        } while (result == 0);

        if (result < 0) {
            continue;
        }

        MC_CARD_INFO *card = &McAccess.card[McAccess.port];

        if (McCheckMCPs2(card) == 0) {
            continue;
        }

        found = 1;

        if (card->formatted == 0) {
            return found;
        }

        McAccess.SetFuncNo(MC_OPERATION_GET_DIR);

        do {
            result = McAccess.Step();
        } while (result == 0);

        if (result < 0) {
            continue;
        }

        if (card->dir_exists != 0) {
            return SAVE_ENABLE_OK;
        }

        free_size = std::max(free_size, card->free_size);
    }

    if (found == 0) {
        return SAVE_ENABLE_NO_CARD;
    }

    if (free_size < 0x190) {
        return SAVE_ENABLE_NO_SPACE;
    }

    return SAVE_ENABLE_OK;
}

s32 MiniEventTextureBlock;

namespace {

// The event item board: the items an event takes, fishing's bait or the rods, in slots five to a row
// behind a window two rows high, with the item's description below: a scene of the game's
// (game:event_items), which says where the slots' window, the words and what the cursor and the bar
// go by are on the board. Its frame's columns are set here, as wide and tall as each language needs.

constexpr int kBarTravel = 68; // how far the scroll bar goes

ui::node::GameScreen &EventItemScreen() {
    static ui::node::GameScreen screen("game:event_items");
    return screen;
}

// A place on the board, from its top left corner.
ui::node::Rect2 BoardPlace(std::string_view path) {
    const ui::node::Rect2 board = EventItemScreen().PlaceOf("event_items/board");
    ui::node::Rect2       at = EventItemScreen().PlaceOf(std::format("event_items/board/{}", path));
    at.x -= board.x;
    at.y -= board.y;
    return at;
}

struct ItemBoard {
    float       left = 0.0f;
    float       top = 0.0f;
    SlotGrid    grid;
    MenuHand    hand;
    float       bar_y = 0.0f;
    ITEM_PACK  *pack = nullptr;
    CTexture   *event_picture = nullptr; // the board for an event's items
    CTexture   *bait_picture = nullptr;  // the board for bait
    bool        ready = false;           // its pictures are loaded
    MenuPointer pointer;
    bool        active = false; // still open after its last tick
};

ItemBoard g_board;

bool Listed(int item) {
    return EventItemListed(item, MiniMenu.fish_mode);
}

// The listed items in the pack's order, and where the n-th sits in the pack.
int ListedSlot(int listed) {
    for (int slot = 0, seen = 0; slot < g_board.pack->num; slot++) {
        if (Listed(g_board.pack->item[slot]) && seen++ == listed) {
            return slot;
        }
    }
    return -1;
}

int BoardRows() {
    return std::max(g_board.pack->num / 5, 1);
}

// Where a place by the first slot is for the one the cursor's on, its row in view.
ui::node::Vec2 BesideCursor(std::string_view path) {
    const ui::node::Rect2 first = BoardPlace("window");
    const ui::node::Rect2 place = BoardPlace(path);
    const Rect            at = g_board.grid.CursorRect();
    return {static_cast<float>(at.x) + place.x - first.x, static_cast<float>(at.y) + place.y - first.y};
}

} // namespace

bool EventItemListed(int item, int fish_mode) {
    if (item < ITEM_DUNGEON_START) {
        return false;
    }
    switch (fish_mode) {
        case EVENT_ITEM_MODE_BAIT:
            return fishing::BaitIndex(item) >= 0;
        case EVENT_ITEM_MODE_ROD:
            return fishing::IsRod(item);
        case EVENT_ITEM_MODE_USABLE:
            return std::find(MiniMenu.usable, MiniMenu.usable + MiniMenu.usable_num, item) != MiniMenu.usable + MiniMenu.usable_num;
        default:
            return true;
    }
}

void InitEventItemSelect(int block, int *usable, ITEM_PACK *pack, int x, int y, int vanish, int fish_mode) {
    GamePad.SetAutoRepeat(PAD_DPAD, 0x1E, 5);
    GamePad.MenuModeOn(0x78);
    StayTex = TexManager.GetTexture(AtoraVibeTextureName, -1);
    MiniMenu.fish_mode = fish_mode;
    MiniEventTextureBlock = block;
    MiniMenu.lang = GetMenuLangFlag();
    s8 lang_y[7] = {0, -0x10, -0x10, -0x10, -0x10, -0x10, -0x10};
    g_board.left = x;
    g_board.top = static_cast<float>(y) + static_cast<float>(lang_y[MiniMenu.lang]) + 20.0f;
    g_board.pack = pack;

    // The usable items before the count: the usable mode lists only them.
    for (MiniMenu.usable_num = 0; MiniMenu.usable_num < 13; MiniMenu.usable_num++) {
        MiniMenu.usable[MiniMenu.usable_num] = usable[MiniMenu.usable_num];
        std::println("itemno = {}", usable[MiniMenu.usable_num]);

        if (usable[MiniMenu.usable_num] < 0) {
            break;
        }
    }

    MiniMenu.event_item_num = 0;

    for (int i = 0; i < pack->num; i++) {
        if (Listed(pack->item[i])) {
            MiniMenu.event_item_num++;
        }
    }

    MiniMenu.selected = -1;
    MiniMenu.vanish = vanish;

    if (MiniMenu.vanish != 0) {
        std::println("vanish after use !");
    } else {
        std::println("exist after use ");
    }

    LOADTEXTURE_INFO2 texture[2] = {
        {"#frame_image#640#" SCREEN_HEIGHT_STR "#4", 0, 0},
        {nullptr,                                    0, 0}
    };
    texture[0].block_no = MiniEventTextureBlock;
    TexManager.DeleteTextureBlock(MiniEventTextureBlock);
    TexManager.CleanUpTextureList();
    TexManager.LoadTextureBlockEX(-1, texture);
    StartReadBG();
    auto *buffer = reinterpret_cast<u_long128 *>(read_buffer);
    buffer = MenuCalcBufAlignment(buffer);
    LoadFileBGMenuData("eventmnu2.pak", buffer);
    ReadBG();

    const ui::node::Rect2 window = BoardPlace("window");
    g_board.grid = SlotGrid(SlotGridLayout{.window = Rect(static_cast<int>(g_board.left) + static_cast<int>(window.x),
                                                          static_cast<int>(g_board.top) + static_cast<int>(window.y), static_cast<int>(window.w),
                                                          static_cast<int>(window.h))});
    g_board.grid.Reset(pack->num);
    g_board.bar_y = BoardPlace("bar_place").y + g_board.top;
    const ui::node::Vec2 hand = BesideCursor("slot_hand");
    g_board.hand.SnapTo(hand.x, hand.y);
    MiniMenu.state = MINI_MENU_FADE_IN;
    g_board.ready = false;
}

namespace {

void LoadBoardPictures() {
    LOADTEXTURE_INFO2 texture[4] = {
        {"#frame_image#640#" SCREEN_HEIGHT_STR "#4", 0, 0},
        {nullptr,                                    0, 0},
        {nullptr,                                    0, 0},
        {nullptr,                                    0, 0}
    };
    texture[0].block_no = MiniEventTextureBlock;
    texture[1].block_no = MiniEventTextureBlock;
    texture[2].block_no = MiniEventTextureBlock;
    BG_READ_INFO *file = GetReadBGFile(0);
    texture[1].name = reinterpret_cast<char *>(GetPackFile(reinterpret_cast<u_int *>(file->buffer), "eventmnu.img", nullptr));
    texture[2].name = reinterpret_cast<char *>(GetPackFile(reinterpret_cast<u_int *>(file->buffer), "fishmnu.img", nullptr));
    TexManager.DeleteTextureBlock(MiniEventTextureBlock);
    TexManager.LoadTextureBlockEX(-1, texture);
    g_board.event_picture = TexManager.GetTexture("eventmnu", -1);
    g_board.bait_picture = TexManager.GetTexture("fishmnu", -1);
    ItemIcon = TexManager.GetTexture("itemicon", -1);
    InitMenuMesSet(MENU_MES_SET_EVENT_ITEM, reinterpret_cast<short *>(GetPackFile(reinterpret_cast<u_int *>(file->buffer), "eventuse.bin", nullptr)));
    CommonMenuMes2.MakeMesWin(0);
    CommonMenuMes2.Step();
    g_board.ready = true;
}

// The pick: the item under the cursor, taken if the board accepts it. Fishing's boards take whatever
// they list (every bait the fishing framework knows, more than usable holds; every rod); an event's
// takes what it asked for, and is answered with any other.
int Pick(int *result) {
    const int  slot = g_board.grid.Cursor() < MiniMenu.event_item_num ? ListedSlot(g_board.grid.Cursor()) : -1;
    ITEM_PACK *pack = g_board.pack;

    if (slot < 0) {
        ComMenuSePlay(MENU_SOUND_REFUSE);
        return 0;
    }

    *result = pack->item[slot];
    bool accepted = MiniMenu.fish_mode != 0 && Listed(*result);

    for (int i = 0; !accepted && MiniMenu.usable[i] >= ITEM_DUNGEON_START && i < 13; i++) {
        accepted = MiniMenu.usable[i] == *result;
    }

    if (accepted && MiniMenu.vanish != 0) {
        pack->item[slot] = 0;
    }

    ComMenuSePlay(MENU_SOUND_CONFIRM);

    if (accepted) {
        return 1;
    }

    std::println("Miss\tselected itemNo = {}", *result);

    if (MiniMenu.fish_mode != 0) {
        MiniMenu.state = MINI_MENU_REFUSED;
        return 0;
    }

    return 1;
}

// The mouse, ahead of the pad's read of this tick: a hover puts the cursor on the slot, the left
// button takes it, the right backs out (or closes a refusal), the wheel moves a row.
void BoardPointer() {
    if (!g_board.pointer.IsOpen()) {
        g_board.pointer.Open();
    }
    const MenuPointerTake take = g_board.pointer.Take(g_board.hand.X(), g_board.hand.Y());
    MenuPointerShow(&g_board.pointer);
    if (!g_board.ready) {
        return;
    }
    if (MiniMenu.state == MINI_MENU_REFUSED) {
        if ((take.clicked & 3) != 0) {
            MenuPointerPress(kInputCircle);
        }
        return;
    }
    if (MiniMenu.state != MINI_MENU_CHOOSING) {
        return;
    }
    if ((take.clicked & 2) != 0) {
        MenuPointerPress(kInputCircle);
        return;
    }
    const int hit = take.pointing ? g_board.grid.Hit(g_board.pointer.x, g_board.pointer.y, MiniMenu.event_item_num) : -1;
    if (hit >= 0 && take.moved && take.wheel == 0.0f) {
        g_board.grid.SetCursor(hit);
        if ((take.clicked & 1) != 0) {
            MenuPointerPress(kInputCross);
        }
    }
    if (take.pointing && take.wheel != 0.0f) {
        MenuPointerPress(take.wheel > 0.0f ? kInputUp : kInputDown);
    }
}

int EventItemSelectKey(int *result) {
    if (!g_board.ready) {
        if (ReadBGSync() != 0) {
            return 0;
        }
        LoadBoardPictures();
    }

    int done = 0;

    switch (MiniMenu.state) {
        case MINI_MENU_REFUSED:
            if (GamePad.Down(PAD_CIRCLE | PAD_CROSS) != 0) {
                MiniMenu.state = MINI_MENU_CHOOSING;
            }

            break;
        case MINI_MENU_CHOOSING: {
            const bool moved = g_board.grid.Move((GamePad.Down(PAD_RIGHT) != 0) - (GamePad.Down(PAD_LEFT) != 0),
                                                 (GamePad.Down(PAD_DOWN) != 0) - (GamePad.Down(PAD_UP) != 0));

            if (moved) {
                ComMenuSePlay(MENU_SOUND_CURSOR);
            }

            if (GamePad.Down(PAD_SQUARE) != 0) {
                SeitonItemBoard(g_board.pack);
                ComMenuSePlay(MENU_SOUND_CONFIRM);
                break;
            }

            if (GamePad.Down(PAD_CROSS) != 0) {
                done = Pick(result);
            } else if (GamePad.Down(PAD_CIRCLE) != 0) {
                ComMenuSePlay(MENU_SOUND_REFUSE);
                *result = -1;
                done = 1;
            }

            break;
        }
        default:
            break;
    }

    const int slot = g_board.grid.Cursor() < MiniMenu.event_item_num ? ListedSlot(g_board.grid.Cursor()) : -1;
    const int item = slot >= 0 ? g_board.pack->item[slot] : 0;
    const int message = 0 < item ? item + 500 : 0;

    if (CommonMenuMes2.mes_made != message) {
        CommonMenuMes2.MakeMesWin(message);
    }

    return done;
}

// The values of the board's frame, wider and taller in the languages with longer words, and of its scroll bar, a tick nearer its row.
void SetEventBoardFrame(ui::node::ScreenValues &values, int lang, int top) {
    constexpr std::array<s8, 7> kTaller = {0, 16, 16, 16, 16, 16, 16};
    constexpr std::array<s8, 7> kWider = {0, 10, 10, 20, 10, 16, 14};
    const float                 height = 228.0f + kTaller[static_cast<std::size_t>(lang)];
    const float                 edge = 6.0f + kWider[static_cast<std::size_t>(lang)];
    values.Set("middle", ui::node::Rect2{28.0f, 0.0f, 210.0f, height});
    values.Set("left_edge", ui::node::Rect2{28.0f - edge, 0.0f, edge, height});
    values.Set("left", ui::node::Rect2{8.0f - edge, 0.0f, 20.0f, height});
    values.Set("right_edge", ui::node::Rect2{238.0f, 0.0f, edge, height});
    values.Set("right", ui::node::Rect2{238.0f + edge, 0.0f, 32.0f, height});

    const ui::node::Rect2 bar = BoardPlace("bar_place");
    const int             rows = BoardRows();
    g_board.bar_y += (static_cast<int>((top + static_cast<int>(bar.y)) + (static_cast<float>(kBarTravel) * g_board.grid.TopRow()) / rows) - g_board.bar_y) / 4.0f;
    values.Set("bar", ui::node::Rect2{bar.x + edge, static_cast<float>(static_cast<int>(g_board.bar_y) - top), bar.w,
                                      static_cast<float>(static_cast<int>(std::min(136.0f / rows, 68.0f)))});
}

// The values of the slots in the window and the items in them, from the board's top left corner; each cut to the window: retail drew each row a
// pixel low, which the rows below hid but which left the window's first line uncovered, a dark line of the town above the top row.
void SetEventSlots(ui::node::ScreenValues &values, const std::string &rows, const std::string &item_rows, const SlotGrid &grid, int top, std::span<const s16> items,
                   int slot_rows, const ui::node::TextureRef &sheet, int alpha) {
    const Rect           window = grid.Layout().window;
    const ui::node::Vec2 cut{static_cast<float>(window.Top()), static_cast<float>(window.Bottom())};
    int                  first = 0;
    while (first < 20 && grid.SlotRect(first * 5).y + 40 <= window.Top()) {
        first++;
    }

    int shown = 0;
    int backs = 0;
    for (int row = first; row < 20 && grid.SlotRect(row * 5).y < window.Bottom() && shown < 4; row++, shown++) {
        const int         y = grid.SlotRect(row * 5).y;
        const std::string back_row = std::format("{}.{}.slots", rows, shown);
        const std::string item_row = std::format("{}.{}.items", item_rows, shown);

        if (row < slot_rows) {
            backs++;
            values.Set(back_row, 5.0);
        }
        values.Set(item_row, 5.0);
        for (int i = 0; i < 5; i++) {
            const std::string back = std::format("{}.{}.", back_row, i);
            const std::string item = std::format("{}.{}.", item_row, i);
            const auto        slot = static_cast<std::size_t>(row * 5 + i);
            values.Set(back + "sheet", sheet);
            values.Set(back + "cut", cut);
            values.Set(item + "has_icon",
                       slot < items.size() && SetItemIcon(values, item + "icon.", items[slot], y + 4, window.Top(), window.Bottom(), 0x80, 0));
            // The icon fades with the board; its shadow as the game rounds one fading by itself.
            values.Set(item + "icon.shadow_alpha", alpha > 0 ? static_cast<double>(MenuAlpha(alpha * 0x50 >> 7) / MenuAlpha(alpha)) : 0.0);
        }
    }

    values.Set(rows, static_cast<double>(backs));
    values.Set(item_rows, static_cast<double>(shown));
    values.Set("slots", ui::node::Vec2{BoardPlace("window").x, static_cast<float>(grid.SlotRect(first * 5).y - top)});
}

void EventItemSelectDraw() {
    if (!g_board.ready) {
        return;
    }

    int alpha = 0x80;

    switch (MiniMenu.state) {
        case MINI_MENU_FADE_IN:
            alpha = MiniMenu.state_time * 8;

            if (alpha > 0x80) {
                alpha = 0x80;
                MiniMenu.state = MINI_MENU_CHOOSING;
            }

            break;
        case MINI_MENU_FADE_OUT:
            alpha = std::max(0x80 - MiniMenu.state_time * 8, 0);

            break;
        default:
            break;
    }

    ui::node::ScreenValues    &values = EventItemScreen().Values();
    const int                  left = static_cast<int>(g_board.left);
    const int                  top = static_cast<int>(g_board.top);
    const ui::node::TextureRef sheet = ui::node::GamePicture(MiniMenu.fish_mode == EVENT_ITEM_MODE_BAIT ? g_board.bait_picture : g_board.event_picture);
    g_board.grid.Ease();

    values.Set("board", ui::node::Vec2{static_cast<float>(left), static_cast<float>(top)});
    values.Set("alpha", static_cast<double>(MenuAlpha(alpha)));
    values.Set("sheet", sheet);

    // Every slot of the pack's, the listed items first: an empty one draws nothing.
    std::array<s16, 100> items{};
    int                  item_count = 0;

    for (int j = 0; j < g_board.pack->num; j++) {
        if (Listed(g_board.pack->item[j])) {
            items[item_count++] = g_board.pack->item[j];
        }
    }

    SetEventSlots(values, "rows", "item_rows", g_board.grid, top, items, g_board.pack->num / 5, sheet, alpha);
    SetEventBoardFrame(values, MiniMenu.lang, top);

    const ui::node::Vec2  frame = BesideCursor("slot_frame");
    const ui::node::Rect2 around = BoardPlace("slot_frame");
    SetCursorFrame(values, "cursor.frame.", frame.x, frame.y, static_cast<int>(around.w), static_cast<int>(around.h), 0, TexManager.GetTexture(AtoraVibeTextureName, -1),
                   alpha);
    const ui::node::Vec2 hand = BesideCursor("slot_hand");
    g_board.hand.Ease(hand.x, hand.y);
    SetCursorHand(values, "cursor.hand.", static_cast<int>(g_board.hand.X()), static_cast<int>(g_board.hand.Y()), 1, 0x40);
    CursorVibeCnt++;

    if (CursorVibeCnt >= 0x405F7E00) {
        CursorVibeCnt = 0;
    }

    // The messages stay the game's windows until message windows are on the framework; the description further left in the languages with longer words.
    constexpr std::array<s8, 7> kWordsLeft = {0, 4, 4, 9, 4, 7, 6};
    const ui::node::Rect2       words = BoardPlace("words");
    const int                   words_x = static_cast<int>(words.x) + left - kWordsLeft[static_cast<std::size_t>(MiniMenu.lang)];
    const int                   words_y = static_cast<int>(words.y) + top;
    values.Set("message", ui::node::ScreenStep([alpha, words_x, words_y](ui::node::Canvas &, const ui::node::Color &) {
                   CommonMenuMes2.edge_alpha = alpha;
                   DrawMenuClsMes(&CommonMenuMes2, words_x, words_y);
               }));
    values.Set("is_refused", MiniMenu.state == MINI_MENU_REFUSED);
    values.Set("refusal", ui::node::ScreenStep([at = EventItemScreen().PlaceOf("event_items/refusal")](ui::node::Canvas &, const ui::node::Color &) {
                   if (CommonMenuMes1.mes_made != 1) {
                       CommonMenuMes1.MakeMesWin(1);
                   }

                   AllFadeForMenu(0);
                   CommonMenuMes1.stay_frame = true;
                   DrawMenuClsMes(&CommonMenuMes1, static_cast<int>(at.x), static_cast<int>(at.y));
               }));
    DrawGameScreen(EventItemScreen());

    if (MiniMenu.state != MINI_MENU_CHOOSING) {
        MiniMenu.state_time++;
    } else {
        MiniMenu.state_time = 0;
    }

    setbilinear(1);
}

/**
 * Frees the event item selection menu's textures and releases the pad.
 */
void EventItemSelectExit() {
    TexManager.DeleteTextureBlock(MiniEventTextureBlock);
    TexManager.CleanUpTextureList();
    GamePad.AutoRepeatOff();
    GamePad.MenuModeOff();
}

} // namespace

int EventItemSelectLoop(int *result) {
    ReadBG();
    int alpha = 0x40;

    switch (MiniMenu.state) {
        case MINI_MENU_CHOOSING:
            alpha = 0x40;
            break;
        case MINI_MENU_FADE_IN:
            alpha = std::max(0x80 - MiniMenu.state_time * 4, 0x40);

            break;
        case MINI_MENU_FADE_OUT:
            alpha = std::min(MiniMenu.state_time * 4 + 0x40, 0x80);

            break;
        default:
            break;
    }

    setbilinear(0);
    FrameImageDraw(alpha, 0x80);
    MenuTextureReload(MiniEventTextureBlock);
    const int done = EventItemSelectKey(result);
    EventItemSelectDraw();
    setbilinear(1);

    if (done != 0) {
        EventItemSelectExit();
    }

    g_board.active = done == 0;
    return done;
}

bool EventItemPointerUpdate() {
    const bool active = std::exchange(g_board.active, false);
    if (!active) {
        return !g_board.pointer.Close();
    }
    BoardPointer();
    return true;
}

int PlayerAllItemCheck(int item) {
    return QuestHostPlayerAllItemCheck(item);
}

s32 GetAddAttachItem(s32 item_no) {
    return item::AttachmentRoll(item_no) >= 0 ? 1 : 0;
}

int TransWepNo(int weapon_no) {
    s32 item_no = weapon_no;

    if (item_no > 0) {
        if (item_no < 0x15) {
            item_no += ITEM_WEAPON_DAGGER_BROKEN - 1;
        } else if ((item_no >= 0x15) && (item_no < 0x21)) {
            item_no += ITEM_WEAPON_WOODENSLINGSHOT_BROKEN - 0x15;
        } else if ((item_no >= 0x21) && (item_no < 0x2E)) {
            item_no += ITEM_WEAPON_MALLET_BROKEN - 0x21;
        } else if ((item_no >= 0x2E) && (item_no < 0x3A)) {
            item_no += ITEM_WEAPON_GOLD_RING_BROKEN - 0x2E;
        } else if ((item_no >= 0x3A) && (item_no < 0x46)) {
            item_no += ITEM_WEAPON_FIGHTING_STICK_BROKEN - 0x3A;
        } else if ((item_no >= 0x46) && (item_no < ITEM_ATTACH_START)) {
            item_no += ITEM_WEAPON_MACHINE_GUN_BROKEN - 0x46;
        }
    }

    return item_no;
}

int TransWepNoNewToOld(int weapon_no) {
    s32 item_no = weapon_no;
    std::println("newitemno is {}", item_no);

    if (item_no >= ITEM_WEAPON_START) {
        if (item_no < ITEM_WEAPON_MARDAN_EINS) {
            item_no -= ITEM_WEAPON_DAGGER_BROKEN - 1;
        } else if ((item_no >= ITEM_WEAPON_WOODENSLINGSHOT_BROKEN) && (item_no < ITEM_WEAPON_MATADOR)) {
            item_no -= ITEM_WEAPON_WOODENSLINGSHOT_BROKEN - 0x15;
        } else if ((item_no >= ITEM_WEAPON_MALLET_BROKEN) && (item_no < ITEM_WEAPON_PLATE_HAMMER)) {
            item_no -= ITEM_WEAPON_MALLET_BROKEN - 0x21;
        } else if ((item_no >= ITEM_WEAPON_GOLD_RING_BROKEN) && (item_no < ITEM_WEAPON_POCKLEKUL)) {
            item_no -= ITEM_WEAPON_GOLD_RING_BROKEN - 0x2E;
        } else if ((item_no >= ITEM_WEAPON_FIGHTING_STICK_BROKEN) && (item_no < ITEM_WEAPON_5_FOOT_NAIL)) {
            item_no -= ITEM_WEAPON_FIGHTING_STICK_BROKEN - 0x3A;
        } else if ((item_no >= ITEM_WEAPON_MACHINE_GUN_BROKEN) && (item_no < ITEM_WEAPON_SNAIL)) {
            item_no -= ITEM_WEAPON_MACHINE_GUN_BROKEN - 0x46;
        }
    }

    std::println("olditemno is {}", item_no);
    return item_no;
}

} // namespace dc::game
