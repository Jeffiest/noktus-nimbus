#include "editmenu.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <format>
#include <print>
#include <span>

#include "battlemenu.hpp"
#include "clsmes.hpp"
#include "dataalloc.hpp"
#include "dataread.hpp"
#include "dun/gameloop.hpp"
#include "edit.hpp"
#include "editloop.hpp"
#include "editpartsinfo.hpp"
#include "frame.hpp"
#include "gamepad.hpp"
#include "localize/localize.hpp"
#include "mainselect.hpp"
#include "memcard.hpp"
#include "menu_draw.hpp"
#include "menu_manual.hpp"
#include "menu_misc.hpp"
#include "menu_save.hpp"
#include "menu_tree.hpp"
#include "menuitemstep.hpp"
#include "platform/input.hpp"
#include "savedata.hpp"
#include "snd.hpp"
#include "text/gametext.hpp"
#include "texture.hpp"
#include "ui/framework.hpp"
#include "ui/georama_requests.hpp"
#include "ui/menu_mouse.hpp"
#include "ui/menu_pointer.hpp"
#include "ui/node/render_canvas.hpp"
#include "ui/node/retail.hpp"
#include "ui/node/root.hpp"

namespace dc::game {

namespace {

/**
 * What the town edit menu is doing, as EditSwitch holds it.
 */
enum class EditMenuState : int {
    Start = 1,        /**< Starting. */
    Select = 2,       /**< Choosing a page. */
    Atora = 3,        /**< Atla page. */
    AtoraMove = 4,    /**< Moving placed parts. */
    Analyze = 5,      /**< Analysis page. */
    Save = 6,         /**< Save page. */
    Option = 7,       /**< Option page. */
    Manual = 8,       /**< Manual page. */
    AtoraIn = 9,      /**< Entering the Atla page. */
    AtoraMoveIn = 10, /**< Entering part moving. */
    AnalyzeIn = 11,   /**< Entering the analysis page. */
    SaveIn = 12,      /**< Entering the save page. */
    OptionIn = 13,    /**< Entering the option page. */
    ManualIn = 14,    /**< Entering the manual page. */
    Exit = 15,        /**< Leaving the menu. */
    AtoraOut = 16,    /**< Leaving the Atla page. */
    AnalyzeOut = 18,  /**< Leaving the analysis page. */
    SaveOut = 19,     /**< Leaving the save page; never set. */
    OptionOut = 20,   /**< Leaving the option page; never set. */
    ManualOut = 21,   /**< Leaving the manual page; never set. */
    OutEnd = 22,      /**< End of the leaving states. */
    Requests = 100,   /**< Port: the request list, over the analysis page. */
};

/**
 * How the edit menu's icons are moving, as EdMenuEffectFlag holds it.
 */
enum class EdMenuIconMove : s16 {
    Still = 0,    /**< Still. */
    MoveFrom = 1, /**< Moving away from the menu. */
    MoveTo = 2,   /**< Moving back to the menu. */
};

/**
 * The edit menu's eased cursor position and current icon selection.
 */
struct EDIT_MENU_CURSOR {
    float x;         /**< Cursor's current screen x, eased toward its target. */
    float y;         /**< Cursor's current screen y, eased toward its target. */
    s8    selection; /**< Index of the selected icon. */
};

constexpr int ICON_MAX = 6;

float            MenuIconPos[ICON_MAX][2];
EDIT_MENU_CURSOR EdCur;
std::array<float, 3> AnalyzeFill;

std::array<s8, ICON_MAX> EditMenuIconID = {13, 10, 11, 5, 4, 6};

int            EdMenuTextureReadEndFlag;
int            EdMenuTextureBlock;
u_long128     *EdMenuWorkBuf;
int            EdMenuExTextureBlock;
int            EdMenuExTextureBlock1;
int            EdMenuExTextureBlock2;
EditMenuState  EditSwitch;
s16            EdMenuRGB;
int            EdEffectCt;
s16            EdMenuHelpWinAlpha;
s16            AnalyzeSelect;
int            EdMenuMesNo2;
int            EdMenuMesMake2;
s16            ButtonAdd;
s16            AnalyzeBackBlockCnt;
EdMenuIconMove EdMenuEffectFlag;
float          EdMenuEffectCt;
float          WindowPos[2];
float          EditMenuWinW;
float          EditMenuWinH;
s16            MakeWin2Flag;

// The main menu's help box, the town ring's (battlemenu/main_ring.cpp).
constexpr int kHelpBoxWidth = 276;
constexpr int kHelpBoxBottom = 452;

// The pages the port draws on the UI framework, which take the mouse.
ui::MenuPointer g_pointer;
bool            g_mouse_page_drawn = false;

// The Journal is open, its icon has moved off, and it isn't closing: its page takes the mouse.
bool JournalTakesPointer() {
    return (EditSwitch == EditMenuState::Manual || EditSwitch == EditMenuState::ManualIn) && EdMenuEffectFlag == EdMenuIconMove::Still &&
           GetNowManualMenuMode() != MANUAL_MODE_CLOSING;
}

int  EditMenuStart();
void EditMenuSelectDraw();
int  EditMenuSelect();
void EditMenuToExitDraw();
int  EditMenuToExit();
void AtoraSelectDraw();
int  AtoraSelect();
void AtoraMoveDraw();
int  AtoraMove();
void ToAnalyzeEditDraw();
void ToAnalyzeEdit();
void AnalyzeEditDraw();
int  AnalyzeEdit();
void FromAnalyzeEditDraw();
void FromAnalyzeEdit();
void EditSaveDraw();
void EditSaveKey();
void OptionDraw();
void EdOptionSelect();
int  EdMenuManualKey();
void EdMenuManualDraw();

} // namespace

int GetNumHowManyItemsHave(int item) {
    COM_ITEM_INFO *info = GetCommonItemInfo(item);

    if (info == nullptr) {
        return 0;
    }

    CDngStatusData *dungeon_status = SaveData->GetDngStatus();

    if (dungeon_status == nullptr) {
        return 0;
    }

    if (info->kind != ITEMKIND_WEAPON) {
        return 0;
    }

    WEAPON_DATA *weapon = GetWeaponData(item);

    if (weapon == nullptr) {
        return 0;
    }

    const std::span weapons = std::span(dungeon_status->chara_weapons[weapon->owner]).first(10);

    return static_cast<int>(std::ranges::count_if(weapons, [item](const WEAPON_HAVE &held) { return item == held.item_no; }));
}

namespace {

/**
 * Returns the number of edit menu icons, one fewer until the manual is available.
 */
int GetEditMenuMax() {
    int icon_max = ICON_MAX;

    if (GetGameFlagForManualMenu() == 0) {
        icon_max--;
    }

    return icon_max;
}

/** The Georama menu's icons (game:georama_menu), the frame and the hand on the chosen one, and where each icon rests. */
ui::node::GameScreen &GeoramaMenuScreen() {
    static ui::node::GameScreen screen("game:georama_menu");
    return screen;
}

/**
 * Where an icon rests: they stand closer in while there's no Journal among them.
 */
ui::node::Rect2 IconPlace(int slot, int icon_max) {
    return GeoramaMenuScreen().PlaceOf(std::format("georama_menu/{}/{}", icon_max == 5 ? "places_without_journal" : "places", slot));
}

/**
 * Gives where the hand rests beside an icon of the edit menu page.
 */
void IconCursorTarget(int selection, float &x, float &y) {
    const ui::node::Rect2 place = IconPlace(selection, GetEditMenuMax());
    x = place.x - 32.0f;
    y = place.y + 2.0f;
}

/**
 * Draws the selected edit menu icon at its resting position.
 */
void DrawMenuIcon(int slot) {
    MENU_ICON_INFO *info = GetMenuIconInfo(EditMenuIconID[slot]);

    ui::node::ScreenValues &values = GeoramaMenuScreen().Values();
    const bool              shown = SetMenuIcon(values, "icons.0.icon.", static_cast<int>(MenuIconPos[slot][0] - 6.0f), static_cast<int>(MenuIconPos[slot][1] - 4.0f), info->id, 1, 0x80, 0x80);
    values.Set("icons", shown ? 1.0 : 0.0);
    values.Set("has_cursor", false);
    DrawGameScreen(GeoramaMenuScreen());
}

/**
 * Returns the resting screen position of one edit menu icon as an x/y pair.
 */
std::array<int, 2> GetEditMenuIconPos(int slot) {
    const ui::node::Rect2 place = IconPlace(slot, GetEditMenuMax());
    return {static_cast<int>(place.x), static_cast<int>(place.y)};
}

/**
 * The values of each edit menu icon at its current position.
 */
void SetMoveMenuIcons(ui::node::ScreenValues &values) {
    // Only assigned for the states below; any other state keeps the previous icon's value.
    int brightness;
    int icon_max = GetEditMenuMax();
    int shown = 0;

    for (int slot = 0; slot < icon_max; slot++) {
        if (EditSwitch == EditMenuState::Select) {
            brightness = 0x80;
        }

        if (EditSwitch >= EditMenuState::AtoraIn && EditSwitch < EditMenuState::AtoraOut) {
            brightness = 0x80 - EdEffectCt * 8;
        }

        if (EditSwitch >= EditMenuState::AtoraOut && EditSwitch < EditMenuState::OutEnd) {
            brightness = EdEffectCt * 8;
        }

        if (brightness < 0) {
            brightness = 0;
        }

        if (brightness > 0x80) {
            brightness = 0x80;
        }

        int icon = EditMenuIconID[slot];
        GetMenuIconInfo(icon);

        int y_offset = 0;
        int x_offset = 0;
        int selected = 0;

        if (slot == EdCur.selection) {
            x_offset = 6;
            y_offset = 2;
            brightness = 0x80;
            selected = 1;
        }

        if (SetMenuIcon(values, std::format("icons.{}.icon.", shown), static_cast<int>(MenuIconPos[slot][0] - x_offset), static_cast<int>(MenuIconPos[slot][1] - y_offset), icon,
                        selected, 0x80, brightness)) {
            shown++;
        }
    }
    values.Set("icons", static_cast<double>(shown));
}

/**
 * Draws each edit menu icon at its current position.
 */
void DrawMoveMenuIcon() {
    SetMoveMenuIcons(GeoramaMenuScreen().Values());
    GeoramaMenuScreen().Values().Set("has_cursor", false);
    DrawGameScreen(GeoramaMenuScreen());
}

/**
 * Moves the edit menu icons one step away from their resting positions.
 *
 * Returns whether every icon has arrived.
 */
bool CalMoveFromMenuIcon() {
    constexpr std::array<std::array<s16, 2>, ICON_MAX> selected_target = {
        {{0x50, 0x34}, {0x50, 0x34}, {0x50, 0x20}, {0x5E, 0x1E}, {0x50, 0x34}, {0x50, 0x34}}
    };
    constexpr int offscreen_x = -262;

    int arrived_count = 0;
    int icon_max = GetEditMenuMax();

    for (int slot = 0; slot < icon_max; slot++) {
        int  arrived_axes = 0;
        bool selected = slot == static_cast<int>(EditSwitch) - static_cast<int>(EditMenuState::AtoraIn);
        int  x = selected ? selected_target[slot][0] : offscreen_x;
        int  y = selected ? selected_target[slot][1] : static_cast<int>(MenuIconPos[slot][1]);

        float delta_x = static_cast<float>(x) - MenuIconPos[slot][0];
        MenuIconPos[slot][0] += delta_x / 4.0f;

        if (static_cast<float>(std::abs(static_cast<int>(delta_x))) < 4.0f) {
            MenuIconPos[slot][0] = static_cast<float>(x);
            arrived_axes++;
        }

        float delta_y = static_cast<float>(y) - MenuIconPos[slot][1];
        MenuIconPos[slot][1] += delta_y / 4.0f;

        if (static_cast<float>(std::abs(static_cast<int>(delta_y))) < 4.0f) {
            MenuIconPos[slot][1] = static_cast<float>(y);
            arrived_axes++;
        }

        if (arrived_axes >= 2) {
            arrived_count++;
        }
    }

    return arrived_count >= icon_max;
}

/**
 * Moves the edit menu icons one step back toward their resting positions.
 *
 * Returns whether every icon has arrived.
 */
bool CalMoveToMenuIcon() {
    int arrived_count = 0;
    int icon_max = GetEditMenuMax();

    for (int slot = 0; slot < icon_max; slot++) {
        int        arrived_axes = 0;
        const auto target = GetEditMenuIconPos(slot);

        float delta_x = static_cast<float>(target[0]) - MenuIconPos[slot][0];
        MenuIconPos[slot][0] += delta_x / 4.0f;

        if (static_cast<float>(std::abs(static_cast<int>(delta_x))) < 2.0f) {
            MenuIconPos[slot][0] = static_cast<float>(target[0]);
            arrived_axes++;
        }

        float delta_y = static_cast<float>(target[1]) - MenuIconPos[slot][1];
        MenuIconPos[slot][1] += delta_y / 4.0f;

        if (static_cast<float>(std::abs(static_cast<int>(delta_y))) < 2.0f) {
            MenuIconPos[slot][1] = static_cast<float>(target[1]);
            arrived_axes++;
        }

        if (arrived_axes >= 2) {
            arrived_count++;
        }
    }

    return arrived_count >= icon_max;
}

/**
 * Deletes the edit menu's texture blocks and releases their textures.
 */
void DeleteEdMenuTextures() {
    std::array<int, 5> blocks = {EdMenuTextureBlock, EdMenuExTextureBlock, EdMenuExTextureBlock1, EdMenuExTextureBlock2, -1};

    MenuTextureDelete(blocks.data());
    TexManager.CleanUpTextureList();
}

/**
 * Releases the edit menu's textures and returns the pad to normal mode.
 */
void EditMenuExit() {
    DeleteEdMenuTextures();
    GamePad.AutoRepeatOff();
    GamePad.MenuModeOff();
}

/**
 * Returns whether to draw the help window given the requested flag.
 *
 * The window is hidden on the Atla page while its event flag is set.
 */
bool GetDrawHelpWindow(int draw) {
    if ((EditSwitch == EditMenuState::AtoraIn || EditSwitch == EditMenuState::Atora || EditSwitch == EditMenuState::AtoraOut) && GetMenuAtraEventFlag()) {
        return false;
    }

    return draw != 0;
}

/**
 * Whether the menu shows its icon list: opening, choosing a page, or closing.
 */
bool OnMainMenu() {
    return EditSwitch == EditMenuState::Start || EditSwitch == EditMenuState::Select || EditSwitch == EditMenuState::Exit;
}

/**
 * Draws the selected icon's help on the framework's help box, as the town ring draws its own: retail's
 * help message, its first line the title.
 */
void DrawMainMenuHelp(int alpha) {
    MENU_ICON_INFO *info = GetMenuIconInfo(EditMenuIconID[EdCur.selection]);
    const s16      *codes = info != nullptr ? CommonMenuMes2.GetTextLineDataTop(info->help_mes_no) : nullptr;

    if (codes == nullptr) {
        return;
    }

    std::string       text = text::GameTextDecode(codes);
    const std::size_t line_end = text.find('\n');
    std::string       title = text.substr(0, line_end);
    std::string       desc = line_end != std::string::npos ? text.substr(line_end + 1) : std::string();

    while (!desc.empty() && (desc.back() == '\n' || desc.back() == ' ')) {
        desc.pop_back();
    }

    int text_x = 0;
    int text_y = 0;
    GetMainMenuRightHelpMsgLangOffset(text_x, text_y);
    ui::HelpBox::DrawTitled(static_cast<int>(WindowPos[0]), kHelpBoxBottom, kHelpBoxWidth, text_x, title, desc, alpha);
}

// The Analysis page's controls line, centred at the foot, as a control tree.
void DrawAnalysisControls() {
    static ui::node::Root   root;
    static ui::node::Label *line = [] {
        root.Content().theme = ui::node::PortScreenTheme();
        return &ui::node::AddGameLabel(root.Content(), {}, 320.0f, 418.0f, 1.0f, ui::ColorWhite, ui::node::HAlign::Center);
    }();
    line->SetText(localize::LocalizeText("requests.analysis", "{square} Requests   {circle} Back"));
    root.Layout();
    ui::node::RenderCanvas canvas;
    root.Draw(canvas);
}

} // namespace

void EditMenuInit(int *texture_blocks, int start_at_atora) {
    StartReadBG();
    auto *buffer = reinterpret_cast<u_long128 *>(EdMenuBuffer.base + (static_cast<std::ptrdiff_t>(EdMenuBuffer.used) * 16));
    EdMenuWorkBuf = buffer + (LoadFileBGMenuData("emenu.pak", buffer) >> 4) + 1;
    EdMenuWorkBuf = MenuCalcBufAlignment(EdMenuWorkBuf);
    EdMenuTextureReadEndFlag = 0;
    EdMenuTextureBlock = texture_blocks[0];
    EdMenuExTextureBlock = texture_blocks[1];
    EdMenuExTextureBlock1 = texture_blocks[2];
    EdMenuExTextureBlock2 = texture_blocks[3];
    StayTex = TexManager.GetTexture("stayframe", -1);
    GamePad.MenuModeOn(0x78);
    GamePad.SetAutoRepeat(PAD_DPAD, 0x1E, 9);
    CommonMenuMes2.mes_made = -1;
    CommonMenuMes3.mes_made = -1;
    MakeWin2Flag = 1;
    EdMenuMesMake2 = 1;
    EdMenuMesNo2 = 0x15;
    EdMenuHelpWinAlpha = 0;
    EdEffectCt = 0;
    CursorVibeCnt = 0;
    EdMenuEffectFlag = EdMenuIconMove::Still;
    EdMenuEffectCt = 0;
    ItemVolumeStep.CheckItemVolume();

    if (start_at_atora != 0) {
        EdMenuTextureReadEndFlag = 1;
        EdMenuRGB = 0x40;
        MenuIconPos[0][0] = 80.0f;
        MenuIconPos[0][1] = 52.0f;
        std::array<int, 2> blocks = {EdMenuTextureBlock, EdMenuExTextureBlock};
        InitMenuAtora1(ATORA_OPEN_PLACE, NowEditMap, blocks.data(), EdMenuWorkBuf);
        InitMenuAtoraSelect(NowEditMap);
        EditSwitch = EditMenuState::Atora;
        CommonMenuMes2.edge_alpha = 0x80;
        CommonMenuMes3.edge_alpha = 0x80;
        return;
    }

    CommonMenuMes2.edge_alpha = 0;
    CommonMenuMes3.edge_alpha = 0;
    EdCur.selection = 0;
    EditSwitch = EditMenuState::Start;
    EdMenuRGB = 0x80;
    WindowPos[1] = 325.0f;
    GetMainMenuRightHelpWinLangOffset(WindowPos[0], WindowPos[1], EditMenuWinW, EditMenuWinH);
    IconCursorTarget(0, EdCur.x, EdCur.y);
    constexpr std::array<s16, ICON_MAX> start_x = {-0xC0, -0xB0, -0xA0, -0x90, -0x80, -0x80};

    for (int slot = 0; slot < GetEditMenuMax(); slot++) {
        MenuIconPos[slot][0] = start_x[slot];
        MenuIconPos[slot][1] = IconPlace(slot, GetEditMenuMax()).y;
    }
}

bool EditMenuTexturesLoading() {
    return EditSwitch == EditMenuState::Start && EdMenuTextureReadEndFlag == 0;
}

int EditMenuLoop() {
    ReadBG();
    int result = 0;

    switch (EditSwitch) {
        case EditMenuState::Select:
            result = EditMenuSelect();
            break;
        case EditMenuState::AnalyzeIn:
            ToAnalyzeEdit();
            break;
        case EditMenuState::AtoraMove:
            result = AtoraMove();
            break;
        case EditMenuState::Analyze:
            result = AnalyzeEdit();
            break;
        case EditMenuState::Requests:
            if (ui::georama_requests::HandleKey()) {
                EditSwitch = EditMenuState::Analyze;
            }
            break;
        case EditMenuState::Atora:
        case EditMenuState::AtoraIn:
        case EditMenuState::AtoraOut:
            result = AtoraSelect();
            break;
        case EditMenuState::AnalyzeOut:
            FromAnalyzeEdit();
            break;
        case EditMenuState::Save:
        case EditMenuState::SaveIn:
        case EditMenuState::SaveOut:
            EditSaveKey();
            break;
        case EditMenuState::Option:
        case EditMenuState::OptionIn:
        case EditMenuState::OptionOut:
            EdOptionSelect();
            break;
        case EditMenuState::Manual:
        case EditMenuState::ManualIn:
        case EditMenuState::ManualOut:
            EdMenuManualKey();
            break;
        case EditMenuState::Exit:
            result = EditMenuToExit();
            break;
        default:
            break;
    }

    EditMenuDraw();
    return result;
}

void EditMenuDraw() {
    int text_x = 0;
    int text_y = 0;

    MenuTextureReload(EdMenuTextureBlock);
    setbilinear(0);
    FrameImageDraw(EdMenuRGB, 0x80);

    switch (EditSwitch) {
        case EditMenuState::Start:
            EditMenuStart();
            break;
        case EditMenuState::Select:
            EditMenuSelectDraw();
            break;
        case EditMenuState::AnalyzeIn:
            ToAnalyzeEditDraw();
            break;
        case EditMenuState::AtoraMove:
            AtoraMoveDraw();
            break;
        case EditMenuState::Analyze:
            AnalyzeEditDraw();
            DrawAnalysisControls();

            // The page has no hand of its own; the mouse's follows the pointer.
            if (g_pointer.IsOpen() && g_pointer.pointing) {
                DrawMenuObjectVibe(0, 0, 1, 0x40);
            }

            break;
        case EditMenuState::Requests:
            AnalyzeEditDraw();
            ui::georama_requests::Draw();
            break;
        case EditMenuState::AnalyzeOut:
            FromAnalyzeEditDraw();
            break;
        case EditMenuState::Atora:
        case EditMenuState::AtoraIn:
        case EditMenuState::AtoraOut:
            AtoraSelectDraw();
            break;
        case EditMenuState::Save:
        case EditMenuState::SaveIn:
        case EditMenuState::SaveOut:
            EditSaveDraw();
            break;
        case EditMenuState::Option:
        case EditMenuState::OptionIn:
        case EditMenuState::OptionOut:
            OptionDraw();
            break;
        case EditMenuState::Manual:
        case EditMenuState::ManualIn:
        case EditMenuState::ManualOut:
            EdMenuManualDraw();
            break;
        case EditMenuState::Exit:
            EditMenuToExitDraw();
            break;
        default:
            break;
    }

    if (EditSwitch == EditMenuState::Select || EditSwitch == EditMenuState::Analyze || EditSwitch == EditMenuState::Requests ||
        JournalTakesPointer()) {
        g_mouse_page_drawn = true;
    }

    CursorVibeCnt++;

    if (CursorVibeCnt >= 1080000000) {
        CursorVibeCnt = 0;
    }

    MenuTextureReload(CommonMenuMes2.tex_block);
    GetMainMenuRightHelpMsgLangOffset(text_x, text_y);
    GetMainMenuRightHelpWinLangOffset(WindowPos[0], WindowPos[1], EditMenuWinW, EditMenuWinH);
    CommonMenuMes2.text_x = static_cast<int>(WindowPos[0] + static_cast<float>(text_x));
    CommonMenuMes2.text_y = static_cast<int>(WindowPos[1] + static_cast<float>(text_y));

    if (EdMenuTextureReadEndFlag != 0) {
        if (EditSwitch == EditMenuState::Exit) {
            EdMenuHelpWinAlpha -= 8;

            if (EdMenuHelpWinAlpha < 0) {
                EdMenuHelpWinAlpha = 0;
            }

            CommonMenuMes2.edge_alpha = EdMenuHelpWinAlpha;
        } else {
            EdMenuHelpWinAlpha += 8;

            if (EdMenuHelpWinAlpha > 0x80) {
                EdMenuHelpWinAlpha = 0x80;
            }

            CommonMenuMes2.edge_alpha += 8;

            if (CommonMenuMes2.edge_alpha > 0x80) {
                CommonMenuMes2.edge_alpha = 0x80;
            }
        }

        if (GetDrawHelpWindow(MakeWin2Flag)) {
            if (EdMenuMesMake2 != 0) {
                EdMenuMesMake2 = CommonMenuMes2.MakeMesWin(EdMenuMesNo2);
            }

            if (OnMainMenu()) {
                DrawMainMenuHelp(EdMenuHelpWinAlpha);
            } else {
                MenuHelpWinDraw(static_cast<int>(WindowPos[0]), static_cast<int>(WindowPos[1]), EditMenuWinW, EditMenuWinH, EdMenuHelpWinAlpha);
                CommonMenuMes2.Step();
                CommonMenuMes2.DrawMesWin();
            }
        }
    }

    setbilinear(1);
}

namespace {

/**
 * Draws the edit menu's opening and enters its page textures once they have been read.
 */
int EditMenuStart() {
    int        icon_max = GetEditMenuMax();

    for (int slot = 0; slot < icon_max; slot++) {
        MenuIconPos[slot][0] += (IconPlace(slot, icon_max).x - MenuIconPos[slot][0]) / 4.0f;
    }

    if (EdMenuRGB > 0x40) {
        EdMenuRGB -= 4;
    }

    int brightness = EdEffectCt * 7;

    if (brightness > 0x80) {
        brightness = 0x80;
    }

    ui::node::ScreenValues &values = GeoramaMenuScreen().Values();
    int                     shown = 0;
    for (int slot = 0; slot < GetEditMenuMax(); slot++) {
        int y_offset = 0;
        int x_offset = 0;
        int icon = EditMenuIconID[slot];
        GetMenuIconInfo(icon);
        int selected = 0;

        if (slot == EdCur.selection) {
            x_offset = 8;
            y_offset = 2;
            brightness = 0x80;
            selected = 1;
        }

        if (SetMenuIcon(values, std::format("icons.{}.icon.", shown), static_cast<int>(MenuIconPos[slot][0] - x_offset), static_cast<int>(MenuIconPos[slot][1] - y_offset), icon,
                        selected, 0x80, brightness)) {
            shown++;
        }
    }
    values.Set("icons", static_cast<double>(shown));
    values.Set("has_cursor", false);
    DrawGameScreen(GeoramaMenuScreen());

    if (ReadBGSync() == 0 && EdMenuTextureReadEndFlag == 0) {
        std::array<LOADTEXTURE_INFO2, 3> textures = {LOADTEXTURE_INFO2{.name = "#frame_menuemenu#640#" SCREEN_HEIGHT_STR "#4"}};
        textures[1].block_no = textures[0].block_no = EdMenuTextureBlock;
        BG_READ_INFO *file = GetReadBGFile(0);
        auto         *pack = reinterpret_cast<u_int *>(file->buffer);
        textures[1].name = reinterpret_cast<char *>(GetPackFile(pack, "editmenu.img", nullptr));
        DeleteEdMenuTextures();
        TexManager.LoadTextureBlockEX(-1, textures.data());
        PerBoardTex = TexManager.GetTexture("perbrd", EdMenuTextureBlock);
        VillageName = TexManager.GetTexture("vilname", -1);
        VillageBar = TexManager.GetTexture("viltag", -1);
        GetAtraMsgReadBuf = reinterpret_cast<s16 *>(GetPackFile(pack, "atrames.bin", nullptr));
        InitMenuMesSet(MENU_MES_SET_ALLMENU, reinterpret_cast<s16 *>(GetPackFile(pack, "allmenu.mes", nullptr)));
        EdMenuTextureReadEndFlag = 1;
    }

    EdEffectCt++;

    if (EdEffectCt >= 17 && EdMenuTextureReadEndFlag != 0) {
        EditSwitch = EditMenuState::Select;
        EdCur.selection = 0;
        EdEffectCt = 0;
    }

    return 0;
}

/**
 * Gives the selection frame of an icon of the edit menu page: the icon and its caption.
 */
ui::Rect IconRect(int slot) {
    float x = 0.0f;
    float y = 0.0f;
    IconCursorTarget(slot, x, y);
    MENU_ICON_INFO *info = GetMenuIconInfo(EditMenuIconID[slot]);
    return ui::Rect(static_cast<int>(x + 18.0f), static_cast<int>(y - 15.0f), info->label_width + 0x4A, 0x28);
}

/**
 * Gives an icon's row for the mouse: from the hand's column to the end of its caption, the rows
 * staggering right as the frames do.
 */
ui::Rect IconRow(int slot) {
    const ui::Rect frame = IconRect(slot);
    return ui::Rect(32, frame.y, frame.Right() - 32, frame.h);
}

/**
 * Draws the edit menu page and its selected icon.
 */
void EditMenuSelectDraw() {
    ui::node::ScreenValues &values = GeoramaMenuScreen().Values();
    SetMoveMenuIcons(values);

    float x = 0.0f;
    float y = 0.0f;
    IconCursorTarget(EdCur.selection, x, y);

    EdCur.x += (x - EdCur.x) / 4.0f;
    EdCur.y += (y - EdCur.y) / 3.0f;

    MENU_ICON_INFO *info = GetMenuIconInfo(EditMenuIconID[EdCur.selection]);
    const ui::Rect  frame = IconRect(EdCur.selection);
    SetCursorFrame(values, "cursor.frame.", static_cast<float>(frame.x), static_cast<float>(frame.y), frame.w, frame.h, 0, StayTex, 0x80);
    SetCursorHand(values, "cursor.hand.", static_cast<int>(EdCur.x), static_cast<int>(EdCur.y), 1, 0x40);
    values.Set("has_cursor", true);
    DrawGameScreen(GeoramaMenuScreen());

    CommonMenuMes2.stay_frame = false;

    if (CommonMenuMes2.mes_made != info->help_mes_no) {
        CommonMenuMes2.MakeMesWin(info->help_mes_no);
    }
}

/**
 * Handles pad input in the edit menu's icon selection.
 */
int EditMenuSelect() {
    int icon_max = GetEditMenuMax();
    int previous = EdCur.selection;

    if (GamePad.Down(PAD_UP | PAD_LEFT) != 0) {
        EdCur.selection--;

        if (EdCur.selection < 0) {
            EdCur.selection = icon_max - 1;
        }
    }

    if (GamePad.Down(PAD_RIGHT | PAD_DOWN) != 0) {
        EdCur.selection++;

        if (icon_max - 1 <= EdCur.selection - 1) {
            EdCur.selection = 0;
        }
    }

    if (previous != EdCur.selection) {
        ComMenuSePlay(MENU_SOUND_CURSOR);
    }

    if (GamePad.Down(PAD_CIRCLE) != 0) {
        ComMenuSePlay(MENU_SOUND_REFUSE);
        EditSwitch = EditMenuState::Exit;
        EdEffectCt = 0;
    } else if (GamePad.Down(PAD_CROSS) != 0) {
        constexpr std::array<EditMenuState, ICON_MAX> next_state = {EditMenuState::AtoraIn, EditMenuState::AtoraMoveIn, EditMenuState::AnalyzeIn, EditMenuState::SaveIn, EditMenuState::OptionIn, EditMenuState::ManualIn};
        EditSwitch = next_state[EdCur.selection];
        ComMenuSePlay(MENU_SOUND_CONFIRM);
        EdEffectCt = 0;
        CommonMenuMes2.mes_made = -1;
        u_long128 *work = EdMenuWorkBuf;

        switch (EditSwitch) {
            case EditMenuState::AtoraIn: {
                std::array<int, 2> blocks = {EdMenuTextureBlock, EdMenuExTextureBlock};
                int                area = GetNowMapTransAtraMap(MapNo);

                if (area < 0 || area > 4) {
                    area = 0;
                }

                std::println("now atra load area = {}", area);
                InitMenuAtora1(ATORA_OPEN_PLACE, NowEditMap, blocks.data(), work);
                InitMenuAtoraSelect(NowEditMap);
                EdMenuEffectFlag = EdMenuIconMove::MoveFrom;
                EdMenuEffectCt = 0;
                EdMenuMesMake2 = 1;
                break;
            }
            case EditMenuState::AtoraMoveIn:
                EditSwitch = EditMenuState::AtoraMove;
                break;
            case EditMenuState::AnalyzeIn:
                CommonMenuAtoraInfo = &EditPartsInfo;
                EdEffectCt = 1;

                std::ranges::fill(AnalyzeFill, 0.0f);
                ButtonAdd = 0;
                AnalyzeBackBlockCnt = 0;
                AnalyzeSelect = 0;
                MakeWin2Flag = 0;
                break;
            case EditMenuState::SaveIn:
                MakeWin2Flag = 0;
                EdMenuEffectFlag = EdMenuIconMove::MoveFrom;
                EdMenuMesMake2 = 1;
                InitMenuSave(SAVE_MENU_MODE_SAVE, EdMenuExTextureBlock, work);
                break;
            case EditMenuState::OptionIn:
                EdMenuMesMake2 = 1;
                EdMenuEffectFlag = EdMenuIconMove::MoveFrom;
                InitMenuOption(OPTION_OPEN_GAME_MENU, EdMenuExTextureBlock, work);
                break;
            case EditMenuState::ManualIn: {
                MakeWin2Flag = 0;
                EdMenuEffectFlag = EdMenuIconMove::MoveFrom;
                std::array<int, 3> blocks = {EdMenuExTextureBlock1, EdMenuExTextureBlock, EdMenuExTextureBlock2};
                InitMenuManual(blocks.data(), work);
                break;
            }
            default:
                break;
        }
    }

    return 0;
}

void EditMenuToExitDraw() { DrawMoveMenuIcon(); }

/**
 * Moves the edit menu offscreen while closing its message windows.
 *
 * Returns 1 once the menu has closed.
 */
int EditMenuToExit() {
    EdMenuRGB += 3;

    if (EdMenuRGB > 0x80) {
        EdMenuRGB = 0x80;
    }

    CommonMenuMes2.edge_alpha -= 9;

    if (CommonMenuMes2.edge_alpha < 0) {
        CommonMenuMes2.edge_alpha = 0;
    }

    CommonMenuMes3.edge_alpha -= 9;

    if (CommonMenuMes3.edge_alpha < 0) {
        CommonMenuMes3.edge_alpha = 0;
    }

    for (int i = 0; i < GetEditMenuMax(); i++) {
        MenuIconPos[i][0] += (-220.0f - MenuIconPos[i][0]) / 4.0f;
    }

    EdEffectCt++;

    if (EdEffectCt > 0x15) {
        EdEffectCt = 0;
        EditMenuStatus.mode = EDIT_MENU_MODE_CLOSED;
        EditMenuStatus.parts = -1;
        EditMenuExit();
        return 1;
    }

    return 0;
}

/**
 * Draws the Atora selection page and its moving icons.
 */
void AtoraSelectDraw() {
    if (EdMenuTextureReadEndFlag == 0 && ReadBGSync() == 0) {
        EdMenuTextureReadEndFlag = 1;
    }

    DrawMenuAtoraSelect();

    switch (EdMenuEffectFlag) {
        case EdMenuIconMove::MoveFrom:
        case EdMenuIconMove::MoveTo:
            DrawMoveMenuIcon();
            break;
        default:
            if (GetMenuAtraEventFlag() == 0) {
                DrawMoveMenuIcon();
            }

            break;
    }
}

/**
 * Processes input and transitions on the Atora selection page.
 */
int AtoraSelect() {
    int result = 0;

    switch (EdMenuEffectFlag) {
        case EdMenuIconMove::MoveFrom:
            if (CalMoveFromMenuIcon()) {
                EditSwitch = EditMenuState::Atora;
                EdMenuEffectFlag = EdMenuIconMove::Still;
                EdMenuEffectCt = 0.0f;
            }

            break;
        case EdMenuIconMove::MoveTo:
            if (CalMoveToMenuIcon()) {
                EditSwitch = EditMenuState::Select;
                EdCur.selection = 0;
                EdCur.x = static_cast<float>((EdCur.selection * 16) + 0x30);
                EdCur.y = static_cast<float>((EdCur.selection * 40) + 0x4C);
            }

            break;
        default:
            switch (MenuAtoraSelectKey()) {
                case ATORA_SELECT_PLACE_EXIT:
                case ATORA_SELECT_PLACE:
                    result = 1;
                    break;
                case ATORA_SELECT_CLOSE:
                    EditSwitch = EditMenuState::AtoraOut;
                    EdMenuEffectFlag = EdMenuIconMove::MoveTo;
                    EdMenuEffectCt = 0.0f;
                    break;
                default:
                    break;
            }

            break;
    }

    if (EdMenuEffectFlag != EdMenuIconMove::Still) {
        EdMenuEffectCt += 1.0f;
        EdEffectCt++;
    } else {
        EdMenuEffectCt = 0.0f;
        EdEffectCt = 0;
    }

    return result;
}

void AtoraMoveDraw() {}

/**
 * Closes the edit menu and hands the town the part-moving mode.
 */
int AtoraMove() {
    EditMenuExit();
    EditMenuStatus.mode = EDIT_MENU_MODE_MOVE;
    return 1;
}

/**
 * Draws the scrolling background panels on the analysis page.
 */
void AnalyzeBackDraw(int alpha, int brightness) {
    AnalyzeBackBlockCnt++;

    if (AnalyzeBackBlockCnt >= 0x10E) {
        AnalyzeBackBlockCnt = 0;
    }

    static ui::node::GameScreen screen("game:analysis_back");
    screen.Values().Set("scroll", ui::node::Vec2{static_cast<float>((AnalyzeBackBlockCnt / 5) - 0x36), 0.0f});
    screen.Values().Set("colour", MenuGrey(brightness, alpha));
    DrawGameScreen(screen);
}

/**
 * Returns the percentage of requested parts that have been collected.
 */
float AnalyzeRequestPer() {
    CEditPartsInfo *info = CommonMenuAtoraInfo;
    auto            total = static_cast<float>(info->parts_max);

    if (total < 1.0f) {
        return 100.0f;
    }

    float done = 0.0f;

    for (s32 request : info->request) {
        if (request != 0) {
            done += 1.0f;
        }
    }

    float percent = 100.0f * done / total;

    if (percent >= 100.0f) {
        percent = 100.0f;
    }

    return percent;
}

} // namespace

void SetAnalyzeBars(ui::node::ScreenValues &values, std::array<float, 3> &fills, const std::array<float, 3> &target, const std::array<float, 3> &percent, float rise) {
    int started = 0;

    for (int bar = 0; bar < 3 && bar == started; bar++) {
        fills[bar] = std::min(fills[bar] + rise, target[bar]);

        const std::string under = std::format("bars.{}.", bar);
        const float       fill = fills[bar];
        const auto        top = static_cast<float>(static_cast<int>(306.0f - fill));
        values.Set(under + "which", static_cast<double>(bar));
        values.Set(under + "body", ui::node::Rect2{0.0f, top, 54.0f, static_cast<float>(static_cast<int>(fill))});
        values.Set(under + "top", ui::node::Rect2{0.0f, top, 54.0f, static_cast<float>(static_cast<int>(std::min(0.08f * fill, 8.0f)))});

        // Its side, a tenth lower. A bar all but empty gives it a row of less than nothing, which retail's call draws the other way up.
        const float edge = 0.1f * fill;
        const int   side_top = static_cast<int>(top + edge);
        const int   side_height = static_cast<int>(static_cast<float>(0x130 - static_cast<int>(top)) - edge);
        values.Set(under + "has_side", fill > 0.0f);
        values.Set(under + "is_turned", side_height < 0);
        values.Set(under + "side", ui::node::Rect2{54.0f, static_cast<float>(side_top + std::min(side_height, 0)), 10.0f, static_cast<float>(std::abs(side_height))});

        auto number = static_cast<int>(100.0f * fill / 144.0f);

        if (percent[bar] < static_cast<float>(number)) {
            number = static_cast<int>(percent[bar]);
        }

        // Its percentage over it, the ones first; the sheet has nine digits to a row and the 9 over them.
        const int digits = GetNumberKeta(number);
        values.Set(under + "percent", ui::node::Vec2{0.0f, top - 30.0f});
        values.Set(under + "digits", static_cast<double>(digits));
        for (int i = 0; i < digits; i++, number /= 10) {
            const int digit = number % 10;
            values.Set(std::format("{}digits.{}.strength", under, i), static_cast<double>(MenuAlpha(0x8C))); // A little past opaque, as retail draws them.
            values.Set(std::format("{}digits.{}.cell", under, i), ui::node::Rect2{digit > 8 ? 0.0f : static_cast<float>(digit * 13), digit > 8 ? 94.0f : 111.0f, 13.0f, 17.0f});
        }

        if (0.4f * target[bar] <= fill) {
            started++;
        }
        values.Set("bars", static_cast<double>(bar + 1));
    }
}

namespace {

/**
 * Draws the analysis page's bars.
 *
 * Returns 1 once the last bar's fill has reached its target.
 */
int AnalyzeBarDraw() {
    float parts_total = 0.0f;
    float parts_complete = 0.0f;
    float elements_total = 0.0f;
    int   elements_done = 0;
    int   parts_done = 0;

    for (int parts = 0; parts < 24; parts++) {
        EDITPARTS_INFO *info = CommonMenuAtoraInfo->GetPartsInfo(parts);

        if (info != nullptr && info->stock > 0) {
            parts_total += 1.0f;

            if (info->obtained != 0) {
                parts_done++;

                if (CommonMenuAtoraInfo->CheckComplete(parts) != 0) {
                    parts_complete += 1.0f;
                }
            }

            for (const auto &element : info->elements) {
                if (element.id < 0) {
                    break;
                }

                elements_total += 1.0f;

                if (element.enabled != 0) {
                    elements_done++;
                }
            }
        }
    }

    for (s16 element : std::span(SaveData->GetElemData(NowEditMap), 128)) {
        if (element > -1) {
            elements_done++;
        }
    }

    auto                 total = static_cast<int>(parts_total + elements_total);
    std::array<float, 3> percent{};
    std::array<float, 3> target{};

    if (total <= 0) {
        percent[0] = 0.0f;
    } else {
        percent[0] = 100.0f * static_cast<float>(parts_done + elements_done) / static_cast<float>(total);
    }

    if (static_cast<int>(parts_total) <= 0) {
        percent[1] = 0.0f;
    } else {
        percent[1] = 100.0f * parts_complete / parts_total;
    }

    percent[2] = AnalyzeRequestPer();

    for (int bar = 0; bar < 3; bar++) {
        target[bar] = 144.0f * percent[bar] / 100.0f;

        if (!(target[bar] <= 144.0f)) {
            target[bar] = 144.0f;
        }
    }

    static ui::node::GameScreen screen("game:analysis_bars");
    SetAnalyzeBars(screen.Values(), AnalyzeFill, target, percent, 2.0f + (2.0f * static_cast<float>(ButtonAdd)));
    DrawGameScreen(screen);

    if (AnalyzeFill[2] == target[2]) {
        return 1;
    }

    return 0;
}

/** The analysis page's three headings (game:analysis_headings). */
ui::node::GameScreen &AnalyzeHeadings() {
    static ui::node::GameScreen screen("game:analysis_headings");
    return screen;
}

/**
 * Gives where the analysis page draws a bar's heading: Collection, Complete, Request.
 */
ui::Rect AnalyzeHeadingRect(int bar) {
    constexpr std::array<const char *, 3> names = {"collection", "complete", "request"};
    const ui::node::Rect2                 place = AnalyzeHeadings().PlaceOf(std::format("analysis_headings/{}", names[bar]));
    return {static_cast<int>(place.x), static_cast<int>(place.y), static_cast<int>(place.w), static_cast<int>(place.h)};
}

/**
 * Draws the analysis page's three bar headings.
 */
void DrawAnalyzeHeadings() { DrawGameScreen(AnalyzeHeadings()); }

/**
 * Draws the line at the bars' feet, as long as it's come so far, and how much of each bar's shadow is over it.
 */
void DrawAnalyzeLine(int length, const std::array<int, 3> &shadows) {
    static ui::node::GameScreen screen("game:analysis_line");
    screen.Values().Set("line", static_cast<double>(length));
    for (int bar = 0; bar < 3; bar++) {
        screen.Values().Set(std::format("shadows.{}.is_shown", bar), shadows[bar] > 0);
        screen.Values().Set(std::format("shadows.{}.width", bar), static_cast<double>(shadows[bar]));
    }
    DrawGameScreen(screen);
}

/**
 * Draws the transition into the analysis page.
 */
void ToAnalyzeEditDraw() {
    MenuTextureReload(EdMenuTextureBlock);
    DrawAnalyzeHeadings();

    auto left = static_cast<float>(0x280 - (EdEffectCt * 16));
    auto width = static_cast<int>(80.0f + left);

    if (left < 0.0f) {
        left = 0.0f;
    }

    width = static_cast<int>(static_cast<float>(width) - left);

    if (width < 0) {
        width = 0;
    }

    FadeTexX(static_cast<int>(left), width, 0x280, 0, "frame_image", 0);
    DrawMoveMenuIcon();
    int alpha = EdEffectCt * 4;

    if (alpha > 0x80) {
        alpha = 0x80;
    }

    int brightness = EdEffectCt + 16;

    if (brightness > 0x40) {
        brightness = 0x40;
    }

    AnalyzeBackDraw(alpha, brightness);
    int  done = 0;
    auto bar = static_cast<float>(EdEffectCt * 20);

    if (640.0f < bar) {
        bar = 640.0f;
    }

    if (560.0f < bar) {
        done = AnalyzeBarDraw();
    }

    std::array<int, 3> shadows{};
    for (int i = 0; i < 3; i++) {
        shadows[i] = std::clamp(static_cast<int>(bar - static_cast<float>(0x75 + i * 0xB5)), 0, 0x3C);
    }
    DrawAnalyzeLine(static_cast<int>(bar), shadows);

    CalMoveFromMenuIcon();
    EdEffectCt++;

    if (done == 1) {
        EdEffectCt = 0;
        AnalyzeSelect = 0;
        EditSwitch = EditMenuState::Analyze;
    }
}

/**
 * Speeds up the transition into the analysis page while any input is held.
 */
void ToAnalyzeEdit() {
    if (GamePad.AllOn()) {
        ButtonAdd = 2;
        EdEffectCt += 4;
    }
}

/**
 * Draws the panels and progress bars on the analysis page.
 */
void AnalyzeEditDraw() {
    DrawMenuIcon(2);
    AnalyzeBackDraw(0x80, 0x40);
    DrawAnalyzeHeadings();
    AnalyzeBarDraw();
    std::array<int, 3> shadows{};
    for (int i = 0; i < 3; i++) {
        shadows[i] = AnalyzeFill[i] > 0.0f ? 0x3C : 0;
    }
    DrawAnalyzeLine(0x280, shadows);
}

/**
 * Leaves the analysis page when circle or cross is pressed. Square opens the port's request list.
 */
int AnalyzeEdit() {
    if (GamePad.Down(PAD_SQUARE)) {
        ComMenuSePlay(MENU_SOUND_CONFIRM);
        ui::georama_requests::Open(EdMenuExTextureBlock);
        EditSwitch = EditMenuState::Requests;
    } else if (GamePad.Down(PAD_CIRCLE | PAD_CROSS)) {
        ComMenuSePlay(MENU_SOUND_REFUSE);
        EditSwitch = EditMenuState::AnalyzeOut;
        AnalyzeSelect = 2;
    }

    return 0;
}

/**
 * Draws the transition out of the analysis page.
 */
void FromAnalyzeEditDraw() {
    DrawMoveMenuIcon();
    int alpha = 0x80 - (EdEffectCt * 10);

    if (alpha < 0) {
        alpha = 0;
    }

    AnalyzeBackDraw(alpha, 0x40);
}

/**
 * Returns the cursor to the edit menu after analysis.
 */
void FromAnalyzeEdit() {
    CalMoveToMenuIcon();
    EdEffectCt++;

    if (EdEffectCt >= 0x10) {
        EdEffectCt = 0;
        MakeWin2Flag = 1;
        EdCur.selection = 2;
        EdCur.x = static_cast<float>((EdCur.selection * 16) + 0x30);
        EdCur.y = static_cast<float>((EdCur.selection * 40) + 0x4C);
        EditSwitch = EditMenuState::Select;
    }
}

/**
 * Draws the save page and its selected icon.
 */
void EditSaveDraw() {
    DrawMenuSave("frame_image");
    setbilinear(0);

    switch (EdMenuEffectFlag) {
        case EdMenuIconMove::MoveFrom:
        case EdMenuIconMove::MoveTo:
            DrawMoveMenuIcon();
            break;
        default:
            DrawMenuIcon(3);
            break;
    }
}

/**
 * Handles pad input on the edit menu's save page.
 */
void EditSaveKey() {
    // Left unset while the icons are still; the fade-out check below then reads it unset.
    int arrived;

    switch (EdMenuEffectFlag) {
        case EdMenuIconMove::MoveFrom:
            arrived = static_cast<int>(CalMoveFromMenuIcon());

            if (arrived) {
                EdMenuEffectFlag = EdMenuIconMove::Still;
                EdMenuEffectCt = 0.0f;
            }

            break;
        case EdMenuIconMove::MoveTo:
            arrived = static_cast<int>(CalMoveToMenuIcon());
            break;
        default:
            break;
    }

    if (EdMenuEffectFlag != EdMenuIconMove::Still) {
        EdMenuEffectCt += 1.0f;
    } else {
        EdMenuEffectCt = 0.0f;
    }

    MenuSaveKey();

    if (SaveMenuEffectFadeOut()) {
        EdMenuEffectFlag = EdMenuIconMove::MoveTo;

        if (arrived) {
            EdEffectCt = 0;
            EditSwitch = EditMenuState::Select;
            MakeWin2Flag = 1;
        }
    }
}

/**
 * Draws the options page and its selected icon.
 */
void OptionDraw() {
    DrawMenuOption();
    setbilinear(0);

    switch (EdMenuEffectFlag) {
        case EdMenuIconMove::MoveFrom:
        case EdMenuIconMove::MoveTo:
            DrawMoveMenuIcon();
            break;
        default:
            DrawMenuIcon(4);
            break;
    }
}

/**
 * Moves the edit menu icons one step for the current icon movement.
 *
 * Returns whether the icons arrived this step.
 */
bool StepMenuIconMove() {
    bool arrived = false;

    switch (EdMenuEffectFlag) {
        case EdMenuIconMove::MoveFrom:
            arrived = CalMoveFromMenuIcon();

            if (arrived) {
                EdMenuEffectFlag = EdMenuIconMove::Still;
                EdMenuEffectCt = 0.0f;
            }

            break;
        case EdMenuIconMove::MoveTo:
            arrived = CalMoveToMenuIcon();
            break;
        default:
            break;
    }

    if (EdMenuEffectFlag != EdMenuIconMove::Still) {
        EdMenuEffectCt += 1.0f;
    } else {
        EdMenuEffectCt = 0.0f;
    }

    return arrived;
}

/**
 * Handles pad input on the edit menu's option page.
 */
void EdOptionSelect() {
    bool arrived = StepMenuIconMove();
    int  key = MenuOptionKey();

    if (OptionMenuFadeOutStart()) {
        EdMenuEffectFlag = EdMenuIconMove::MoveTo;

        if (arrived && key) {
            EdEffectCt = 0;
            EditSwitch = EditMenuState::Select;
            MakeWin2Flag = 1;
        }
    }
}

/**
 * Handles pad input on the edit menu's manual page.
 */
int EdMenuManualKey() {
    bool arrived = StepMenuIconMove();
    int  key = MenuManualKey();

    if (GetNowManualMenuMode() == MANUAL_MODE_CLOSING) {
        EdMenuEffectFlag = EdMenuIconMove::MoveTo;

        if (arrived && key) {
            EdEffectCt = 0;
            EditSwitch = EditMenuState::Select;
            MakeWin2Flag = 1;
        }
    }

    return 0;
}

/**
 * Draws the manual page and its selected icon.
 */
void EdMenuManualDraw() {
    MenuManualDraw();
    setbilinear(0);

    switch (EdMenuEffectFlag) {
        case EdMenuIconMove::MoveFrom:
        case EdMenuIconMove::MoveTo:
            DrawMoveMenuIcon();
            break;
        default:
            DrawMenuIcon(5);
            break;
    }
}

} // namespace

bool EditMenuMouseOpen() {
    const bool drawn = g_mouse_page_drawn;
    g_mouse_page_drawn = false;
    return drawn;
}

void EditMenuMouseUpdate() {
    if (!g_pointer.IsOpen()) {
        // What is held as the menu opens (the press that opened it) acts only once let go.
        g_pointer.Open();
    }
    ui::MenuPointerShow(&g_pointer);

    const ui::MenuPointerTake take = g_pointer.Take(EdCur.x, EdCur.y);
    if (JournalTakesPointer()) {
        // The Journal as the battle menu's works it, once its icon has moved off and while it isn't closing.
        ui::JournalPointer(take, g_pointer.x, g_pointer.y);
        return;
    }
    if (!take.pointing) {
        return;
    }

    const float x = g_pointer.x;
    const float y = g_pointer.y;
    int         pressed = 0;

    switch (EditSwitch) {
        case EditMenuState::Select: {
            int hit = -1;

            for (int slot = 0; slot < GetEditMenuMax(); slot++) {
                if (IconRow(slot).Contains(x, y)) {
                    hit = slot;
                }
            }

            if (hit >= 0 && hit != EdCur.selection && (take.moved || (take.clicked & 1) != 0)) {
                EdCur.selection = static_cast<s8>(hit);
                ComMenuSePlay(MENU_SOUND_CURSOR);
            }

            if ((take.clicked & 1) != 0 && hit >= 0) {
                pressed = kInputCross;
            }

            break;
        }
        case EditMenuState::Analyze:
            if ((take.clicked & 1) != 0 && AnalyzeHeadingRect(2).Contains(x, y)) {
                pressed = kInputSquare;
            }

            break;
        case EditMenuState::Requests:
            // The list follows the hand itself (ListView); the wheel moves through it, and the page
            // arrows turn the pages.
            if (take.wheel > 0.0f) {
                pressed = kInputUp;
            } else if (take.wheel < 0.0f) {
                pressed = kInputDown;
            } else if ((take.clicked & 1) != 0) {
                const int arrow = ui::georama_requests::PageArrowAt(x, y);
                pressed = arrow < 0 ? kInputLeft : arrow > 0 ? kInputRight
                                                             : 0;
            }

            break;
        default:
            break;
    }

    if (pressed == 0 && (take.clicked & 2) != 0) {
        pressed = kInputCircle;
    }

    ui::MenuPointerPress(pressed);
}

void EditMenuMouseRelease() {
    g_pointer.Close();
}

} // namespace dc::game
