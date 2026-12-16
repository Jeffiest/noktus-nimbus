#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <string>
#include <vector>

#include "battlemenu/internal.hpp"
#include "menu_tree.hpp"
#include "ui/node/render_canvas.hpp"
#include "ui/node/retail.hpp"
#include "ui/node/root.hpp"

namespace dc::battlemenu {

using namespace dc::game;
using namespace dc::localize;

namespace {

using detail::DecodeItemNamePort;
using detail::DecodeMesFromBuffer;
using detail::RefreshBtlMenuTextures;

/**
 * Bitflags indicating which customization actions are available for a weapon.
 */
enum class WeaponActionBit : int {
    Upgrade = 1 << 1,
    Synthesize = 1 << 2,
    BuildUpEntry = 1 << 3,
    BuildUpReady = 1 << 4,
};

/**
 * Returns a pointer to the weapon currently highlighted in the Weapon Menu.
 */
WEAPON_HAVE *GetNowSelectWeaponPort() {
    if (BtlMenuStatusPt == nullptr) {
        return nullptr;
    }
    return &BtlMenuStatusPt->chara_weapons[static_cast<int>(WepMenu.chara)][static_cast<int>(WepMenu.weapon_slot)];
}

/**
 * Computes the bitmask of available upgrade, synthesis, and build-up actions for a weapon.
 */
int NowWeaponStatusValuePort(WEAPON_HAVE *weapon) {
    if (weapon == nullptr) {
        return 0;
    }

    int status = 0;
    if (weapon->experience >= GetWeaponMaxExp(weapon) || GetNowItemNum(ITEM_POWERUP_POWDER, MenuItemPackPt) > 0) {
        status |= static_cast<int>(WeaponActionBit::Upgrade);
    }
    if (WeaponStatusBreakEnable(weapon) != 0) {
        status |= static_cast<int>(WeaponActionBit::Synthesize);
    }
    status |= static_cast<int>(WeaponActionBit::BuildUpEntry);

    int build_up = 0;
    if (WeaponStatusBuildUp(weapon, build_up) > 0 && GetNowWeaponAttachNum(weapon) == 0 && build_up > 0) {
        status |= static_cast<int>(WeaponActionBit::BuildUpReady);
    }
    if (IsNotBuildUpWeapon(weapon->item_no) != 0) {
        status &= ~static_cast<int>(WeaponActionBit::BuildUpEntry);
        status &= ~static_cast<int>(WeaponActionBit::BuildUpReady);
    }
    return status;
}

/**
 * Draws the names of the weapons either side of the cursor in the game's message window, laying them out again
 * whenever a name or level changes, and the name frame under them while the page is at its top level.
 */
void WeaponNameDrawPort(int y, int selected_only, int alpha) {
    std::array<int, 4> previous_mes{};
    std::array<int, 4> previous_level{};

    MenuTextureReload(AtoraNameMes.tex_block);
    int slot = WepMenu.weapon_slot - 1;

    for (int i = 0; i < 4; i++) {
        previous_mes[i] = AtoraNameMes.mes_no[i];
        previous_level[i] = AtoraNameMes.values[i];
    }

    int x = static_cast<int>(22.0f + WeaponPos + static_cast<float>(slot * 0xD6));
    AtoraNameMes.value_signed = true;

    for (int i = 0; i < 3; i++) {
        int mes_no = 999;
        int level = 0;

        const bool hidden = x < -140 || x > 630 || (selected_only == 1 && slot != WepMenu.weapon_slot) || slot < 0 || slot > 9 ||
                            ((WepMenu.state == WEP_STATE_STATUS_BREAK_EFFECT || WepMenu.state == WEP_STATE_BUILDUP_EFFECT) && slot == WepMenu.weapon_slot) ||
                            (WepMenu.mode > WEP_MENU_LIST && slot != WepMenu.weapon_slot) ||
                            (WepMenu.state != WEP_STATE_REPAIR_EFFECT && WepMenu.state >= WEP_STATE_STATUS_BREAK_EFFECT && WepMenu.state < WEP_STATE_WARNING) ||
                            (WepMenu.state == WEP_STATE_LEVELUP_EFFECT && slot != WepMenu.weapon_slot);
        if (!hidden) {
            mes_no = GetWeaponMsgNo(&DngWepHavePt[slot]);

            if (mes_no < 0 || slot < 0) {
                mes_no = 999;
            }

            if (mes_no > 100) {
                AtoraNameMes.GetMesWidth_system(mes_no);
                level = DngWepHavePt[slot].level;
            }
        }

        int width = AtoraNameMes.GetMesWidth_system(mes_no);
        AtoraNameMes.mes_no[i] = mes_no;
        AtoraNameMes.values[i] = level;
        int name_x = GetWeaponNamePutX(x + 0x42, width);

        if (level > 0) {
            name_x -= 8;

            if (level / 10 > 0) {
                name_x -= 8;
            }
        }

        AtoraNameMes.line_pos[i].x = name_x;
        AtoraNameMes.line_pos[i].y = y;
        x += 0xD6;
        slot++;
    }

    for (int i = 0; i < 4; i++) {
        if (AtoraNameMes.line_pos[i].y > 180) {
            AtoraNameMes.line_pos[i].y = y;
            AtoraNameMes.mes_no[i] = 999;
        }
    }

    for (int i = 0; i < 4; i++) {
        if (AtoraNameMes.mes_no[i] != previous_mes[i] || AtoraNameMes.values[i] != previous_level[i]) {
            AtoraNameMes.mes_made = -1;
            AtoraNameMes.MakeMesWin(150);
            break;
        }
    }

    AtoraNameMes.edge_alpha = alpha;
    AtoraNameMes.Step();
    AtoraNameMes.DrawMesWin();

    if (WepMenu.mode == WEP_MENU_LIST && WepMenu.state == WEP_STATE_IDLE) {
        CTexture *frame = TexManager.GetTexture(const_cast<char *>("frame_image"), -1);

        if (frame != nullptr) {
            TexManager.ReloadTexture(GetVif1Packet(), frame->block);
            reinterpret_cast<sceGsTex0 *>(&frame->tex0)->bits.tcc = 0;
            sceGsTexa texa = mgTexa;
            texa.AEM = 1;
            texa.TA0 = 0x80;
            // The picture drawn darkened through the plain call, its own alpha not taken (TCC off) under the GS's TEXA as retail set it.
            static ui::node::GameScreen backdrop("game:menu_backdrop");
            ui::node::ScreenValues     &values = backdrop.Values();
            constexpr ui::node::Rect2   part{0.0f, 330.0f, 260.0f, 118.0f};
            values.Set("is_coloured", false);
            values.Set("is_plain", true);
            values.Set("picture", ui::node::GamePicture(frame));
            values.Set("place", part);
            values.Set("region", part);
            values.Set("colour", MenuGrey(0x40, alpha));
            values.Set("before", ui::node::ScreenStep{[texa](ui::node::Canvas &, const ui::node::Color &) mutable { MGSetGsTEXA(&texa); }});
            values.Set("after", ui::node::ScreenStep{[](ui::node::Canvas &, const ui::node::Color &) { MGSetGsTEXA(nullptr); }});
            DrawGameScreen(backdrop);
        }
    }
}

// How wide a line of the menus' letters is at a size, as the scenes' labels lay it out.
int LineWidth(const std::string &line, float scale) {
    ui::node::Root root;
    root.Content().theme = ui::node::RetailTheme();
    return static_cast<int>(ui::node::AddGameLabel(root.Content(), line, 0.0f, 0.0f, scale, ui::ColorWhite).CombinedMinimumSize().x);
}

int WidestLine(const std::vector<std::string> &lines, float scale) {
    int widest = 0;
    for (const std::string &line : lines) {
        widest = std::max(widest, LineWidth(line, scale));
    }
    return widest;
}

void SetLines(ui::node::ScreenValues &values, const std::string &under, const std::vector<std::string> &lines) {
    values.Set(under + "lines", static_cast<double>(lines.size()));
    for (std::size_t i = 0; i < lines.size(); i++) {
        values.Set(std::format("{}lines.{}.text", under, i), lines[i]);
    }
}

// Where the menu's scene puts a question's box and its answers: confirm, break (a longer question) or discard.
ui::node::Rect2 PromptPlace(std::string_view question, std::string_view piece) {
    return WeaponMenuScreen().PlaceOf(std::format("weapon_menu/{}_{}", question, piece));
}

ui::node::Vec2 Place(int x, int y) { return {static_cast<float>(x), static_cast<float>(y)}; }

/**
 * The values of a weapon action's question (game:weapon_prompt) at `under` in a screen's: a box as wide as its lines need, and YES and NO.
 */
void SetWeaponPrompt(ui::node::ScreenValues &values, const std::string &under, const ui::node::Rect2 &box, const ui::node::Rect2 &answers,
                     std::string_view fallback_prompt) {
    std::string prompt = DecodeMesFromBuffer(CommonMenuMes1.buff, CommonMenuMes1.mes_made);
    if (prompt.empty()) {
        prompt = std::string(fallback_prompt);
    }

    std::vector<std::string> lines = ui::WrapText(prompt, 220, 0.92f);
    if (lines.empty()) {
        lines.emplace_back(prompt);
    }

    const int box_w = std::clamp(WidestLine(lines, 0.92f) + 44, 212, 260);
    const int box_h = 34 + static_cast<int>(lines.size() - 1) * 20;
    values.Set(under + "box", ui::node::Rect2{box.x, box.y, static_cast<float>(box_w), static_cast<float>(box_h)});
    values.Set(under + "text_place", ui::node::Vec2{box.x + static_cast<float>(box_w / 2), box.y + 10.0f});
    values.Set(under + "answers", ui::node::Vec2{answers.x, answers.y});
    SetLines(values, under, lines);
}

/**
 * The values of a warning over the weapon menu (game:weapon_warning), in the screen's middle; false where the game's message window is to say it.
 */
bool SetWeaponWarning(ui::node::ScreenValues &values, const std::string &under) {
    const std::string msg = DecodeMesFromBuffer(CommonMenuMes1.buff, CommonMenuMes1.mes_made);
    if (msg.empty()) {
        return false;
    }

    const std::vector<std::string> lines = ui::WrapText(msg, 320, 0.92f);
    const int                      box_w = std::clamp(WidestLine(lines, 0.92f) + 52, 260, 380);
    const int                      box_h = 38 + static_cast<int>(lines.size() - 1) * 22;
    const int                      box_y = (480 - box_h) / 2 - 16;
    values.Set(under + "box", ui::node::Rect2{static_cast<float>((640 - box_w) / 2), static_cast<float>(box_y), static_cast<float>(box_w), static_cast<float>(box_h)});
    values.Set(under + "text_place", Place(320, box_y + 12));
    SetLines(values, under, lines);
    return true;
}

/**
 * The values of the action plates (game:weapon_actions) at `under` in a screen's; false with no weapon to act on. Steps their blinking.
 */
bool SetWeaponActions(ui::node::ScreenValues &values, const std::string &under, int alpha) {
    WEAPON_HAVE *weapon = GetNowSelectWeaponPort();
    if (weapon == nullptr) {
        return false;
    }

    const int repair_items = GetNowItemNum(ITEM_REPAIR_POWDER, MenuItemPackPt);
    const int options = NowWeaponStatusValuePort(weapon);

    values.Set(under + "alpha", static_cast<double>(MenuAlpha(alpha)));
    // While a weapon is being chosen to equip, its plate shows pressed, as the game's lit EQUIP does; ATTRIBUTE stands out while one is.
    values.Set(under + "equipping", WepMenu.state == WEP_STATE_EQUIP);
    values.Set(under + "attribute", Place(WepMenu.mode == WEP_MENU_ELEMENT ? 2 + 0x28 : 2, 55));

    int repair_bright = 0x80;
    if (repair_items <= 0 || weapon->durability_f == static_cast<float>(weapon->durability)) {
        repair_bright = 0x48;
    }
    static int warm_cnt = 0;
    const int  default_no = GetDefaultWeaponNo(WepMenu.chara);
    if ((weapon->durability_f <= 0.1f * weapon->durability || weapon->item_no == default_no) && repair_items > 0) {
        repair_bright = std::abs(static_cast<int>(50.0f * std::sin(static_cast<float>(warm_cnt) / 12.0f))) + 0x78;
        warm_cnt = (warm_cnt + 1) % 1000000;
    }
    values.Set(under + "repair", static_cast<double>(MenuAlpha(repair_bright)));

    static int level_blink_cnt = 0;
    level_blink_cnt = (level_blink_cnt + 1) % 1000000;

    int build = 0;
    WeaponStatusBuildUp(weapon, build);
    const bool ready = build > 0 && GetNowWeaponAttachNum(weapon) == 0;
    const int  glow = ready ? std::abs(static_cast<int>(40.0f * std::sin(static_cast<float>(level_blink_cnt) / 12.0f))) : 0;
    values.Set(under + "build_up_glow", static_cast<double>(MenuAlpha(0x80 + glow)));

    // The three a weapon may lack, each in the next row free.
    struct Entry {
        const char *shown;
        const char *place;
    };
    constexpr std::array<Entry, 3> kEntries = {{{"can_upgrade", "upgrade"}, {"can_break", "status_break"}, {"can_build_up", "build_up"}}};
    int                            row = 4;
    for (std::size_t i = 0; i < kEntries.size(); i++) {
        const bool shown = (options & (1 << (i + 1))) != 0;
        values.Set(under + kEntries[i].shown, shown);
        if (shown) {
            values.Set(under + kEntries[i].place, Place(2, 3 + 26 * row++));
        }
    }

    values.Set(under + "discarding", WepMenu.state == WEP_STATE_SCRAP_PROMPT || WepMenu.state == WEP_STATE_SCRAP_CONFIRM);
    return true;
}

namespace {

// The most targets the build-up list shows at once: vanilla's weapons have three at most; a pack's chart may give more,
// and the list then scrolls.
constexpr int kBuildUpRows = 5;

// The first target the build-up list shows, kept so the list moves only when the cursor leaves it.
int           build_up_top = 0;
ui::ScrollBar build_up_bar;

int BuildUpFirstRowY(int y) {
    return y + CommonMenuMes1.char_height + 0x1E;
}

// Moves the list's first row so the cursor's row shows, for the list and the hand cursor alike; returns it.
int FollowBuildUpCursor(int cursor, int count) {
    if (cursor < build_up_top) {
        build_up_top = cursor;
    } else if (cursor >= build_up_top + kBuildUpRows) {
        build_up_top = cursor - kBuildUpRows + 1;
    }
    build_up_top = std::clamp(build_up_top, 0, std::max(0, count - kBuildUpRows));
    return build_up_top;
}

} // namespace

/**
 * The values of the list of what a weapon may be built up to (game:build_up_list) at `under` in a screen's, for one standing at x and y on the
 * screen; false with no weapon.
 */
bool SetBuildUpList(ui::node::ScreenValues &values, const std::string &under, int x, int y, int cursor) {
    WEAPON_HAVE *weapon = GetNowSelectWeaponPort();
    if (weapon == nullptr) {
        return false;
    }

    const std::vector<WEP_BUILDUP_INFO> builds = BuildUpChoices(weapon);
    const int                           count = static_cast<int>(builds.size());
    const int                           shown = std::min(count, kBuildUpRows);

    const int previous_top = build_up_top;
    FollowBuildUpCursor(cursor, count);

    std::string header = DecodeMesFromBuffer(CommonMenuMes1.buff, 0x75);
    if (header.empty()) {
        header = LocalizeText("weaponmenu.buildup.prompt", "Select weapon to build up to:");
    }

    const std::vector<std::string> h_lines = ui::WrapText(header, 220, 0.86f);
    const int                      header_h = std::max(1, static_cast<int>(h_lines.size())) * 20 + 14;
    values.Set(under + "box", ui::node::Rect2{-14.0f, -12.0f, 252.0f, static_cast<float>(header_h + shown * 0x26 + 22)});
    SetLines(values, under, h_lines);

    values.Set(under + "rows_place", Place(0x10, BuildUpFirstRowY(y) - y));
    values.Set(under + "rows", static_cast<double>(shown));
    for (int i = 0; i < shown; i++) {
        const int               target = build_up_top + i;
        const WEP_BUILDUP_INFO &build = builds[static_cast<std::size_t>(target)];
        const bool              known = build.enabled != 0 && build.weapon_no > 0;
        const bool              selected = target == cursor;
        const std::string       row = std::format("{}rows.{}.", under, i);
        values.Set(row + "name", known ? DecodeItemNamePort(build.weapon_no, "???") : std::string("???"));
        values.Set(row + "brightness", static_cast<double>(MenuAlpha(selected ? 0x88 : 0x68)));
        values.Set(row + "chosen", selected && known);
        values.Set(row + "other", !(selected && known));
    }

    const bool scrolls = count > kBuildUpRows;
    values.Set(under + "scrolls", scrolls);
    if (scrolls) {
        build_up_bar.Update(build_up_top != previous_top);
        values.Set(under + "scroll_bar", ui::node::ScreenStep([x, y, count, shown](ui::node::Canvas &canvas, const ui::node::Color &) {
                       build_up_bar.Draw(canvas, x + 0xE2, BuildUpFirstRowY(y), shown * 0x26 - 7, count, kBuildUpRows, build_up_top, 0x80);
                   }));
    }
    return true;
}

} // namespace

namespace {

// A weapon's model in the list, at its depth, under the menu's one light: turning where it's chosen, raised as it's equipped.
void DrawWeaponModel(CCharacter *model, float depth, bool equipped, bool selected, int alpha) {
    sceVu0FMATRIX light_dir;
    sceVu0FMATRIX light_col;
    sceVu0FVECTOR ambient;
    MGGetPLight(light_dir, light_col);
    MGGetAmbient(ambient);

    sceVu0FVECTOR direction = {0.3f, 1.0f, 0.3f, 0.0f};
    sceVu0FVECTOR normal;
    sceVu0Normalize(normal, direction);
    sceVu0FMATRIX dir = {
        {normal[0], 0.0f, 0.0f, 0.0f},
        {normal[1], 0.0f, 0.0f, 0.0f},
        {normal[2], 0.0f, 0.0f, 0.0f},
        {0.0f,      0.0f, 0.0f, 0.0f}
    };
    sceVu0FMATRIX col = {
        {96.0f, 96.0f, 96.0f, 0.0f},
        {0.0f,  0.0f,  0.0f,  0.0f},
        {0.0f,  0.0f,  0.0f,  0.0f},
        {0.0f,  0.0f,  0.0f,  0.0f}
    };
    sceVu0FVECTOR bright = {80.0f, 80.0f, 80.0f, static_cast<float>(alpha)};
    MGSetPLight(dir, col);
    MGSetAmbient(bright);

    MenuTextureReload(MenuExtendReadBlock);
    float         spin = 0.0f;
    sceVu0FVECTOR position = {depth, -1.3f, 0.0f, 1.0f};

    if (model != nullptr) {
        if (equipped != 0) {
            position[1] = -1.3f + std::sin(WepFrameRate);
            WepFrameRate = std::min(static_cast<float>(PI), WepFrameRate + 0.34906587f);
            if (static_cast<float>(PI) != WepFrameRate) {
                spin = 0.0f;
            }
        }

        MENU_WEP_POLY_OFFSET *offset = &MenuWepPolyOffset[static_cast<int>(WepMenu.chara)];
        position[0] += offset->position[0];
        position[1] += offset->position[1];
        model->SetPosition(position);
        const float scale = offset->scale;
        model->SetScale(scale, scale, scale);

        if (selected != 0) {
            spin = static_cast<float>(PI_D * (CursorVibeCnt % 219 - 110) / 110);
        }

        if (MenuWepLevelUp.operation_kind == WEP_EFFECT_NONE ||
            MenuWepLevelUp.operation_kind == WEP_EFFECT_RECOVER ||
            MenuWepLevelUp.operation_kind == WEP_EFFECT_BUILDUP) {
            float rot_x = -HALF_PI;
            if (rot_x > PI_D) {
                rot_x -= PI;
            }
            if (spin > PI_D) {
                spin -= PI;
            }
            float rot_z = 0.62831855f;
            if (rot_z > PI_D) {
                rot_z -= PI;
            }
            model->SetRotation(rot_x, spin, rot_z);
        }

        model->Draw();
    }

    MGSetPLight(light_dir, light_col);
    MGSetAmbient(ambient);
}

// The values of a weapon of the list (game:weapon_card) at `under` in a screen's, its card's left edge at x: its model and what's over it, or the mark of an empty place, and the board
// and arrows of one being fitted. `model` is null for one whose model isn't read, which shows nothing but those.
void SetWeaponCard(ui::node::ScreenValues &values, const std::string &under, int x, float depth, CCharacter *model, WEAPON_HAVE *weapon, CTexture *shadow, bool equipped, bool selected, int alpha) {
    const bool has_weapon = model != nullptr;
    const bool fitting = WepMenu.mode == WEP_MENU_ATTACH_TAGS || WepMenu.mode == WEP_MENU_ATTACH_SOCKETS ||
                         WepMenu.mode == WEP_MENU_ATTACH_BOARD || WepMenu.mode == WEP_MENU_ATTACH_WEAPON;

    values.Set(under + "position", ui::node::Vec2{static_cast<float>(x), 0.0f});
    values.Set(under + "sheet", ui::node::GamePicture(WepStatus));
    values.Set(under + "alpha", static_cast<double>(MenuAlpha(alpha)));
    values.Set(under + "has_shadow", shadow != nullptr);
    values.Set(under + "shadow", ui::node::GamePicture(shadow));
    values.Set(under + "shadow_alpha", static_cast<double>(MenuAlpha(static_cast<unsigned char>(alpha * 9 / 40))));

    values.Set(under + "has_weapon", has_weapon);
    if (has_weapon) {
        values.Set(under + "model", ui::node::ScreenStep([model, depth, equipped, selected, alpha](ui::node::Canvas &, const ui::node::Color &) {
                       DrawWeaponModel(model, depth, equipped, selected, alpha);
                   }));
        const bool summary = !fitting;
        values.Set(under + "has_summary", summary);
        if (summary) {
            SetWeaponGauges(values, under + "gauges.", weapon, equipped, alpha);
            values.Set(under + "has_values", SetWeaponValues(values, under + "values.", weapon, alpha));
        }
        values.Set(under + "equipped", equipped);
        SetWeaponStars(values, under + "stars.", weapon, alpha);
        // The one chosen has its abilities told in the message beside it.
        values.Set(under + "has_options_beside", !selected);
        if (!selected) {
            SetWeaponOptions(values, under + "options_beside.", weapon, alpha);
        }
        values.Set(under + "has_sockets", fitting);
        if (fitting) {
            const float width = static_cast<float>(GetWeaponHoleNum(weapon->item_no) * 0x12 + 10) * (selected ? 1.0f : 0.75f);
            SetWeaponSockets(values, under + "sockets.", static_cast<int>(static_cast<float>(x + 0x52) - width), 0xB8, weapon, alpha, {static_cast<float>(x), 0.0f});
        }
    }

    const bool nothing = weapon->item_no < ITEM_WEAPON_START && (!selected || WepMenu.state != WEP_STATE_STATUS_BREAK_EFFECT);
    values.Set(under + "has_nothing", nothing);
    values.Set(under + "nothing.alpha", static_cast<double>(MenuAlpha(alpha)));

    values.Set(under + "has_board", fitting);
    if (fitting) {
        SetPageArrows(values, under + "arrows.", 0xE6, 0xD4);
        values.Set(under + "arrows.alpha", static_cast<double>(MenuAlpha(alpha)));
        SetWeaponBoard(values, under + "board.", weapon, 0, 0, alpha);
    }
    const bool options = fitting || WepMenu.mode == WEP_MENU_LIST;
    values.Set(under + "has_options", options);
    if (options) {
        SetWeaponOptions(values, under + "options.", weapon, alpha);
    }

}

} // namespace

namespace {

// The values of the weapons of the list in view (game:weapon_menu's cards), the first at x, and the steps over them: their names, the screen's sides
// fading; and the chosen one's abilities.
void SetWeaponCards(ui::node::ScreenValues &values, int x, float depth, int chara, int alpha) {
    const int     equipped_slot = BtlMenuStatusPt->equipped_weapon_slot[chara];
    const int     cursor = WepMenu.weapon_slot;
    sceVu0FVECTOR ref = {0.0f, 0.0f, -45.0f, 1.0f};
    sceVu0FVECTOR pos = {0.0f, 0.0f, 60.0f, 1.0f};

    MenuCamera.SetRef(ref);
    MenuCamera.SetPos(pos);

    int shown = 0;

    for (int i = 0; i < 10; i++, x += 0xD6, depth += 16.0f) {
        int draw_alpha = alpha;

        if (x < -0x60 || (WepMenu.mode >= WEP_MENU_ATTACH_WEAPON && i != cursor)) {
            continue;
        }
        if (x >= 0x277) {
            break;
        }

        WEAPON_HAVE *weapon = &DngWepHavePt[i];
        const int    is_equipped = (i == equipped_slot) ? 1 : 0;
        const int    is_selected = (i == cursor) ? 1 : 0;

        if (is_selected != 0) {
            if (WepMenu.state == WEP_STATE_STATUS_BREAK_EFFECT) {
                if (MenuWepLevelUp.effect_state == WEP_EFFECT_STATE_BREAK_PLAY) {
                    draw_alpha = std::max(0, static_cast<int>(128.0f - 4.0f * MenuWepLevelUp.effect_timer));
                } else if (MenuWepLevelUp.effect_state == WEP_EFFECT_STATE_BREAK_DONE) {
                    draw_alpha = MenuWepLevelUp.lost_default_weapon ? 0 : std::min(0x80, static_cast<int>(MenuWepLevelUp.effect_timer));
                }
            }
            MenuMes.alpha = draw_alpha;
        } else {
            if (WepMenu.mode > WEP_MENU_LIST || WepMenu.state >= WEP_STATE_LEVELUP_EFFECT) {
                continue;
            }
        }

        if (MenuExTextureReadFlag != MENU_EX_TEX_READY) {
            continue;
        }

        CCharacter *frame = nullptr;
        CTexture   *shadow = nullptr;

        if (weapon->item_no >= ITEM_WEAPON_START && GetNowTestNo() == 1) {
            if (is_equipped != 0) {
                constexpr const char *shadows[6] = {"kagetoan", "kagesyao", "kagegoro", "kageruby", "kageunga", "kageozu"};
                shadow = TexManager.GetTexture(const_cast<char *>(shadows[static_cast<int>(WepMenu.chara)]), -1);
            }

            const int frame_no = GetMenuWeaponModelFrameNo(i);
            if (frame_no >= 0) {
                frame = &DngWeaponFrm[frame_no];
                MenuWeaponSpSet(frame, weapon);
            }
        }

        // Four at most reach the screen, a card every 214 pixels.
        SetWeaponCard(values, std::format("cards.{}.card.", shown++), x, depth, frame, weapon, shadow, is_equipped != 0, is_selected != 0, draw_alpha);

        if (frame != nullptr) {
            // The message of the chosen one's abilities beside it, out of sight for the others.
            MenuMes.draw_x = is_selected != 0 ? x + 0xA0 : 0x280;
            MenuMes.draw_y = is_selected != 0 ? 0xA0 + 0xE : 0;
        }

        switch (WepMenu.mode) {
            case WEP_MENU_ATTACH_TAGS:
            case WEP_MENU_ATTACH_SOCKETS:
            case WEP_MENU_ATTACH_BOARD:
            case WEP_MENU_ATTACH_WEAPON:
            case WEP_MENU_LIST:
                MenuMes.mode = MENU_CLSMES_OFF;
                break;
            default:
                MenuMes.mode = MENU_CLSMES_OPTIONS;
                break;
        }
    }

    values.Set("cards", static_cast<double>(shown));

    const bool fitting = WepMenu.mode == WEP_MENU_ATTACH_TAGS || WepMenu.mode == WEP_MENU_ATTACH_WEAPON || WepMenu.mode == WEP_MENU_ATTACH_SOCKETS ||
                         WepMenu.mode == WEP_MENU_ATTACH_BOARD;
    values.Set("has_names", MenuExTextureReadFlag == MENU_EX_TEX_READY);
    values.Set("names", ui::node::ScreenStep([fitting, alpha](ui::node::Canvas &, const ui::node::Color &) { WeaponNameDrawPort(0x72, fitting ? 1 : 0, alpha); }));
    values.Set("has_cards_fade", !fitting);
    values.Set("cards_fade", ui::node::ScreenStep([dim = WepMenu.mode != WEP_MENU_LIST ? 1 : 0](ui::node::Canvas &, const ui::node::Color &) {
                   FadeTexX(0, 0xCC, 0x1AE, 0xD2, const_cast<char *>("frame_image"), dim);
               }));
    bool has_abilities = false;
    if (WepMenu.state != WEP_STATE_STATUS_BREAK_EFFECT) {
        MenuMes.Step();
        has_abilities = MenuMes.SetList(values, "abilities.");
    }
    values.Set("has_abilities", has_abilities);
}

} // namespace

namespace {

// The values of the six members' faces (game:weapon_menu's), easing towards their places either side of the one whose weapons are shown, alone
// where one is being fitted; and the arrows beside the face while the list has the cursor, blinking outwards.
void SetWeaponFaces(ui::node::ScreenValues &values, bool fitting, int alpha) {
    values.Set("badge", ui::node::GamePicture(BtStatus));

    for (int i = 0; i < 6; i++) {
        const std::string at = std::format("faces.{}.", i);
        const int         target = (SysChara[i].chara - WepMenu.chara) * 0x6E + 0x10E;
        SysChara[i].x += (static_cast<float>(target) - SysChara[i].x) / 4.0f;

        const bool shown = !fitting || i == WepMenu.chara;
        values.Set(at + "shown", shown);
        if (!shown) {
            continue;
        }

        // Three faces to each column of the sheet; one not met yet is the sheet's question mark.
        const int  face = SysChara[i].chara;
        const bool met = i < BtlMenuStatusPt->party_size;
        const int  u = !met ? 0x8C : face > 2 ? 0x6A : 0;
        const int  v = !met ? 0x8C : (face % 3) * 0x6A;
        values.Set(at + "place", Place(static_cast<int>(SysChara[i].x), 0));
        values.Set(at + "sheet", ui::node::GamePicture(met ? MenuCharaFace : BtStatus));
        values.Set(at + "cell", ui::node::Rect2{static_cast<float>(u), static_cast<float>(v), 106.0f, 106.0f});
        values.Set(at + "colour", MenuGrey(alpha, alpha));
    }

    values.Set("has_faces", true);
    values.Set("faces_fade", ui::node::ScreenStep([](ui::node::Canvas &, const ui::node::Color &) {
                   FadeTexX(0xDC, 0x32, 0x172, 0x32, const_cast<char *>("frame_image"), 0);
               }));

    static int arrow_ct = 0;
    const bool listing = WepMenu.mode == WEP_MENU_LIST;
    if (!fitting && listing) {
        arrow_ct = (arrow_ct + 1) % 1000000;
    }
    const int step = (arrow_ct % 30) / 10 * 2;
    values.Set("has_list_arrows", !fitting && listing && arrow_ct % 50 < 30);
    values.Set("list_arrows_alpha", static_cast<double>(MenuAlpha(alpha)));
    values.Set("left_arrow", Place(-step, 0));
    values.Set("right_arrow", Place(step, 0));
}

} // namespace

ui::node::GameScreen &WeaponMenuScreen() {
    static ui::node::GameScreen screen("game:weapon_menu");
    return screen;
}

namespace {

// A control's place in a part whose own place is given by a value, worked out from where it's to be rather than where the last tick's layout had it:
// `path` from the weapon menu's scene, `part` the piece of it placed, at (x, y) now.
ui::node::Rect2 PlaceFrom(const std::string &part, const std::string &path, float x, float y) {
    ui::node::GameScreen &screen = WeaponMenuScreen();
    const ui::node::Rect2 at = screen.PlaceOf("weapon_menu/" + part);
    ui::node::Rect2       place = screen.PlaceOf("weapon_menu/" + part + "/" + path);
    place.x += x - at.x;
    place.y += y - at.y;
    return place;
}

// The card of the weapon being fitted, whose left edge settles at 80.
constexpr float   kFittedX = 80.0f;
const std::string kFittedCard = "cards/0/card/weapon_card";

ui::node::Rect2 WeaponAnswerPlace(const std::string &prompt, const std::string &name, std::string_view question) {
    const ui::node::Rect2 answers = PromptPlace(question, "answers");
    return PlaceFrom(prompt + "/weapon_prompt/answers", name, answers.x, answers.y);
}

} // namespace

ui::node::Rect2 WeaponBoardRowPlace(int page, int row) {
    std::string path;
    switch (page) {
        case WEP_TAG_STATUS:
            path = row < 2 ? std::format("status/weapon_page_status/gauge_cursors/{}/cursor", row)
                           : std::format("status/weapon_page_status/value_cursors/{}/cursor", std::min(row - 2, 3));
            break;
        case WEP_TAG_ELEMENT:
            path = std::format("element/weapon_page_element/cursors/{}/cursor", std::min(row, 4));
            break;
        default:
            path = std::format("monster/weapon_page_monster/{}/{}/cursor", row < 5 ? "left_cursors" : "right_cursors", row % 5);
            break;
    }
    return PlaceFrom(kFittedCard, "board/weapon_board/" + path, kFittedX, 0.0f);
}

ui::node::Rect2 WeaponBoardTabPlace(int page) {
    return PlaceFrom(kFittedCard, std::format("board/weapon_board/tab_areas/{}/area", page), kFittedX, 0.0f);
}

ui::node::Rect2 WeaponSocketPlace(int socket) {
    const int holes = GetWeaponHoleNum(DngWepHavePt[std::clamp(static_cast<int>(WepMenu.weapon_slot), 0, 9)].item_no);
    return PlaceFrom(kFittedCard + "/weapon/sockets/weapon_sockets", std::format("cursors/{}/cursor", std::clamp(socket, 0, 5)),
                     kFittedX + 82.0f - static_cast<float>(holes * 0x12), 184.0f);
}

ui::node::Rect2 WeaponActionPlace(int row) {
    return WeaponMenuScreen().PlaceOf(std::format("weapon_menu/actions/weapon_actions/areas/{}/area", std::clamp(row, 0, 6)));
}

ui::node::Rect2 WeaponElementPlace(int element) {
    return WeaponMenuScreen().PlaceOf(
        std::format("weapon_menu/attributes/weapon_board/element/weapon_page_element/choice_cursors/{}/cursor", std::clamp(element, 0, 4)));
}

ui::node::Rect2 BuildUpRowPlace(int row) {
    const ui::node::Rect2 list = WeaponMenuScreen().PlaceOf("weapon_menu/build_up");
    return PlaceFrom("build_up/build_up_list/rows", std::format("cursors/{}/cursor", std::clamp(row, 0, kBuildUpRows - 1)), list.x + 16.0f,
                     static_cast<float>(BuildUpFirstRowY(static_cast<int>(list.y))));
}

int BuildUpTargetAt(float x, float y) {
    const int count = static_cast<int>(BuildUpChoices(GetNowSelectWeaponPort()).size());
    for (int row = 0; row < kBuildUpRows && build_up_top + row < count; row++) {
        // The banner the cursor frames, not the frame about it.
        const ui::node::Rect2 frame = BuildUpRowPlace(row);
        if (x >= frame.x + 2.0f && x < frame.x + 2.0f + 0xCC && y >= frame.y + 8.0f && y < frame.y + 8.0f + 0x1F) {
            return build_up_top + row;
        }
    }
    return -1;
}

namespace {

// Which row of the action plates the cursor is on: the first four are always there, the others in the rows free.
int WeaponActionRow() {
    const int cursor = WepMenu.board.cursor;
    if (cursor < WEP_ACTION_LEVELUP) {
        return cursor;
    }
    const int options = NowWeaponStatusValuePort(&DngWepHavePt[static_cast<int>(WepMenu.weapon_slot)]);
    int       row = 3;
    for (int i = 4; cursor >= i; i++) {
        if (options & (1 << (i - 3))) {
            row++;
        }
    }
    return row;
}

// What the weapon menu's cursor frames, from its scene.
ui::node::Rect2 WeaponMenuCursorPlace() {
    ui::node::GameScreen &screen = WeaponMenuScreen();
    const PERSONAL_BOARD &board = WepMenu.board;
    const bool            no = board.cursor != 0;

    if (WepMenu.state == WEP_STATE_SCRAP_PROMPT) {
        return screen.PlaceOf("weapon_menu/actions/weapon_actions/discard_cursor");
    }
    if (WepMenu.state == WEP_STATE_SCRAP_CONFIRM) {
        return WeaponAnswerPlace("discard", WepMenu.confirm[0] != 0 ? "discard_no_cursor" : "discard_yes_cursor", "discard");
    }

    switch (WepMenu.mode) {
        case WEP_MENU_ACTION:
            return screen.PlaceOf(std::format("weapon_menu/actions/weapon_actions/cursors/{}/cursor", std::clamp(WeaponActionRow(), 0, 6)));
        case WEP_MENU_ELEMENT:
            return WeaponElementPlace(WepMenu.element);
        case WEP_MENU_LEVELUP_CONFIRM:
        case WEP_MENU_BUILDUP_CONFIRM:
            return WeaponAnswerPlace("prompt", no ? "no_cursor" : "yes_cursor", "confirm");
        case WEP_MENU_STATUS_BREAK_CONFIRM:
            return WeaponAnswerPlace("prompt", no ? "no_cursor" : "yes_cursor", "break");
        case WEP_MENU_BUILDUP_SELECT:
        case WEP_MENU_BUILDUP_PREVIEW:
            // The list scrolls past five targets: the row as shown.
            return BuildUpRowPlace(board.cursor - FollowBuildUpCursor(board.cursor, static_cast<int>(BuildUpChoices(GetNowSelectWeaponPort()).size())));
        case WEP_MENU_ATTACH_WEAPON:
            return screen.PlaceOf("weapon_menu/fitted_cursor");
        case WEP_MENU_ATTACH_SOCKETS:
            return WeaponSocketPlace(board.cursor);
        case WEP_MENU_ATTACH_BOARD: {
            if (board.cursor_area == PERSONAL_BOARD_AREA_TRASH) {
                return screen.PlaceOf("weapon_menu/trash/trash_can/attachment_cursor");
            }
            ui::node::Rect2       place = screen.PlaceOf("weapon_menu/board/item_board/attachment_cursor");
            const ui::node::Rect2 cells = screen.PlaceOf("weapon_menu/board/item_board/cell_area");
            place.x += static_cast<float>(board.cursor % 5) * (cells.w / 5.0f);
            place.y += static_cast<float>((board.cursor - board.top_row * 5) / 5) * (cells.h / 4.0f);
            return place;
        }
        case WEP_MENU_ATTACH_TAGS:
            return WeaponBoardRowPlace(WepMenu.tag_page, WepMenu.tag_row);
        default:
            return screen.PlaceOf("weapon_menu/card_cursor");
    }
}

// Where the hand points at what it frames from: how far in from its top left, by what that is.
ui::node::Vec2 WeaponMenuHandPlace(const ui::node::Rect2 &frame) {
    const auto from = [&](float x, float y) { return ui::node::Vec2{frame.x + x, frame.y + y}; };

    if (WepMenu.state == WEP_STATE_SCRAP_PROMPT || WepMenu.state == WEP_STATE_SCRAP_CONFIRM) {
        return from(-25.0f, 4.0f);
    }

    switch (WepMenu.mode) {
        case WEP_MENU_ACTION:
            return from(-25.0f, 6.0f);
        case WEP_MENU_ELEMENT:
            return from(-26.0f, 6.0f);
        case WEP_MENU_LEVELUP_CONFIRM:
        case WEP_MENU_BUILDUP_CONFIRM:
        case WEP_MENU_STATUS_BREAK_CONFIRM:
            return from(-24.0f, 6.0f);
        case WEP_MENU_BUILDUP_SELECT:
        case WEP_MENU_BUILDUP_PREVIEW:
            return from(-24.0f, 8.0f);
        case WEP_MENU_ATTACH_WEAPON:
            return from(-18.0f, 24.0f);
        case WEP_MENU_ATTACH_SOCKETS:
        case WEP_MENU_ATTACH_BOARD:
            return from(-12.0f, 8.0f);
        case WEP_MENU_ATTACH_TAGS:
            return from(-28.0f, 6.0f);
        default: {
            const ui::node::Rect2 hand = WeaponMenuScreen().PlaceOf("weapon_menu/card_hand");
            return {hand.x, hand.y};
        }
    }
}

} // namespace

void PortWeaponMenuDraw() {
    ui::node::GameScreen   &screen = WeaponMenuScreen();
    ui::node::ScreenValues &values = screen.Values();

    RefreshBtlMenuTextures();
    int alpha = 0x80;

    if (WepMenu.state == WEP_STATE_OPEN) {
        alpha = std::min(0x80, WepMenu.counter * 9);
    } else if (WepMenu.state == WEP_STATE_CLOSE) {
        alpha = std::max(0, 0x80 - WepMenu.counter * 9);
    }

    const bool fitting = WepMenu.mode == WEP_MENU_ATTACH_WEAPON || WepMenu.mode == WEP_MENU_ATTACH_SOCKETS || WepMenu.mode == WEP_MENU_ATTACH_BOARD ||
                         WepMenu.mode == WEP_MENU_ATTACH_TAGS;
    SetWeaponFaces(values, fitting, alpha);

    int   target_x = 0;
    float target_depth = 0.0f;
    if (WepMenu.mode >= WEP_MENU_ATTACH_WEAPON) {
        const int slot = WepMenu.weapon_slot;
        target_x = static_cast<int>(80.0f - static_cast<float>(slot * 0xD6));
        target_depth = 2.0f + (-11.0f + 16.0f * -slot);
    } else {
        target_x = 0xE8 - WepMenu.weapon_slot * 0xD6;
        target_depth = 2.0f + 16.0f * -WepMenu.weapon_slot;
    }

    WeaponPos += (static_cast<float>(target_x) - WeaponPos) / 4.0f;
    WepPolyPos += (target_depth - WepPolyPos) / 4.0f;

    int weapon_alpha = alpha;
    if (WepMenu.state == WEP_STATE_UNK_3) {
        weapon_alpha = alpha - 9;
    } else if (WepMenu.state == WEP_STATE_CHARA_CHANGE) {
        weapon_alpha = WepMenu.counter * 5;
    }
    weapon_alpha = std::clamp(weapon_alpha, 0, 0x80);

    SetWeaponCards(values, static_cast<int>(WeaponPos), WepPolyPos, WepMenu.chara, weapon_alpha);

    values.Set("has_powders", !fitting);
    if (!fitting) {
        // Where its names stand from the window, wherever the language's width has that.
        const ui::node::Rect2 window = screen.PlaceOf("weapon_menu/powders/powder_counts");
        const ui::node::Rect2 names = screen.PlaceOf("weapon_menu/powders/powder_counts/names");
        const ui::node::Rect2 powders = screen.PlaceOf("weapon_menu/powders");
        SetPowderCounts(values, "powders.", {powders.x + names.x - window.x, powders.y + names.y - window.y}, alpha);
    }

    // What the mode shows over the weapons.
    const int mode = WepMenu.mode;
    values.Set("has_prompt", mode == WEP_MENU_LEVELUP_CONFIRM || mode == WEP_MENU_BUILDUP_CONFIRM || mode == WEP_MENU_STATUS_BREAK_CONFIRM);
    values.Set("has_preview", mode == WEP_MENU_BUILDUP_PREVIEW);
    values.Set("has_preview_board", false);
    values.Set("has_build_up", false);
    values.Set("has_attributes", mode == WEP_MENU_ELEMENT);
    values.Set("has_actions", false);
    values.Set("has_member_arrows", mode == WEP_MENU_LIST && BtlMenuStatusPt->party_size > 1);
    values.Set("has_board", fitting);
    values.Set("has_held", false);

    switch (mode) {
        case WEP_MENU_LEVELUP_CONFIRM:
            SetWeaponPrompt(values, "prompt.", PromptPlace("confirm", "box"), PromptPlace("confirm", "answers"), LocalizeText("weaponmenu.upgrade.confirm", "Upgrade. Confirm?"));
            break;
        case WEP_MENU_BUILDUP_CONFIRM:
            SetWeaponPrompt(values, "prompt.", PromptPlace("confirm", "box"), PromptPlace("confirm", "answers"), LocalizeText("weaponmenu.buildup.confirm", "Build-up. Confirm?"));
            break;
        case WEP_MENU_STATUS_BREAK_CONFIRM:
            SetWeaponPrompt(values, "prompt.", PromptPlace("break", "box"), PromptPlace("break", "answers"), LocalizeText("weaponmenu.break.confirm", "Status break this weapon?\nWeapon disappears."));
            break;
        case WEP_MENU_BUILDUP_PREVIEW:
            values.Set("dim.colour", ui::node::Color{0.0f, 0.0f, 0.0f, MenuAlpha(0x40)});
            SetPageArrows(values, "preview_arrows.", static_cast<int>(screen.PlaceOf("weapon_menu/preview_arrows").y), 0xD4);
            values.Set("preview_arrows.alpha", static_cast<double>(MenuAlpha(alpha)));
            if (const std::vector<WEP_BUILDUP_INFO> builds = BuildUpChoices(GetNowSelectWeaponPort());
                WepMenu.board.cursor >= 0 && WepMenu.board.cursor < static_cast<int>(builds.size())) {
                values.Set("has_preview_board", true);
                SetWeaponBoard(values, "preview.", GetNowSelectWeaponPort(), 1, builds[static_cast<std::size_t>(WepMenu.board.cursor)].weapon_no, 0x80);
            }
            [[fallthrough]];
        case WEP_MENU_BUILDUP_SELECT: {
            const ui::node::Rect2 list_at = screen.PlaceOf("weapon_menu/build_up");
            values.Set("has_build_up", SetBuildUpList(values, "build_up.", static_cast<int>(list_at.x), static_cast<int>(list_at.y), WepMenu.board.cursor));
            break;
        }
        case WEP_MENU_ELEMENT:
            SetWeaponBoard(values, "attributes.", GetNowSelectWeaponPort(), 0, 0, 0x80);
            [[fallthrough]];
        case WEP_MENU_ACTION:
            values.Set("has_actions", SetWeaponActions(values, "actions.", weapon_alpha));
            break;
        case WEP_MENU_LIST:
            SetPageArrows(values, "member_arrows.", static_cast<int>(screen.PlaceOf("weapon_menu/member_arrows").y), 0x96);
            values.Set("member_arrows.alpha", static_cast<double>(MenuAlpha(alpha)));
            break;
        case WEP_MENU_ATTACH_WEAPON:
        case WEP_MENU_ATTACH_SOCKETS:
        case WEP_MENU_ATTACH_BOARD:
        case WEP_MENU_ATTACH_TAGS: {
            const ui::node::Rect2 board_at = screen.PlaceOf("weapon_menu/board");
            SetPersonalBoard(values, "board.", static_cast<int>(board_at.x), static_cast<int>(board_at.y), WepMenu.board.page, alpha);
            SetCommonTrush(values, "trash.");
            values.Set("trash.alpha", static_cast<double>(MenuAlpha(alpha)));
            if (BtlHaveItemPt->item_no >= ITEM_ATTACH_START) {
                values.Set("has_held", SetHeldItem(values, "held.", static_cast<int>(SysCur[0]), static_cast<int>(SysCur[1]), 2, -0xC));
            }
            break;
        }
        default:
            break;
    }

    const int slot = std::clamp(static_cast<int>(WepMenu.weapon_slot), 0, 9);
    WepMenu.weapon_slot = static_cast<s8>(slot);

    // What the cursor frames, and the hand pointing at it from its left.
    WEAPON_HAVE   *chosen = GetNowSelectWeaponPort();
    ui::node::Rect2 frame = WeaponMenuCursorPlace();
    ui::node::Vec2  hand = WeaponMenuHandPlace(frame);

    // An empty place's own frame, but where the cursor is on something else.
    const bool elsewhere = WepMenu.state == WEP_STATE_SCRAP_PROMPT || WepMenu.state == WEP_STATE_SCRAP_CONFIRM || WepMenu.mode == WEP_MENU_ATTACH_BOARD ||
                           WepMenu.mode == WEP_MENU_ATTACH_TAGS;
    if (chosen != nullptr && chosen->item_no < ITEM_WEAPON_START && !elsewhere) {
        frame = screen.PlaceOf("weapon_menu/empty_cursor");
    }

    int cursor_x = static_cast<int>(hand.x);
    int cursor_y = static_cast<int>(hand.y);

    DNG_CONSUMABLE *consumables = BtlMenuStatusPt->consumable_items;
    int             cursor_alpha = 0x40;
    if (WepMenu.mode > WEP_MENU_LIST) {
        if (BtlHaveItemPt->item_no >= ITEM_ATTACH_START) {
            cursor_x += 0x12;
            cursor_y += 0xE;
            cursor_alpha = 0x80;
        } else if ((WepMenu.mode == WEP_MENU_ATTACH_SOCKETS && DngWepHavePt[slot].attach[WepMenu.board.cursor].item_no >= ITEM_ATTACH_START) ||
                   (WepMenu.mode == WEP_MENU_ATTACH_BOARD && consumables[WepMenu.board.cursor].id >= ITEM_ATTACH_START)) {
            cursor_x += 10;
            cursor_y += 0x18;
            cursor_alpha = 0x60;
        }
    }

    SysCur[0] += (static_cast<float>(cursor_x) - SysCur[0]) / 4.0f;
    SysCur[1] += (static_cast<float>(cursor_y) - SysCur[1]) / 4.0f;

    values.Set("has_warning", false);
    values.Set("has_warning_message", false);
    values.Set("has_discard", WepMenu.state == WEP_STATE_SCRAP_CONFIRM);
    values.Set("has_cursor", false);

    switch (WepMenu.state) {
        case WEP_STATE_OPEN:
        case WEP_STATE_CLOSE:
        case WEP_STATE_CHARA_CHANGE:
        case WEP_STATE_LEVELUP_EFFECT:
        case WEP_STATE_STATUS_BREAK_EFFECT:
        case WEP_STATE_BUILDUP_EFFECT:
        case WEP_STATE_REPAIR_EFFECT:
            CommonMenuMes1.auto_pos = MES_POS_NONE;
            break;
        case WEP_STATE_WARNING:
        case WEP_STATE_SCRAP_REFUSED: {
            const bool framed = SetWeaponWarning(values, "warning.");
            values.Set("has_warning", framed);
            values.Set("has_warning_message", !framed);
            values.Set("warning_message", ui::node::ScreenStep([](ui::node::Canvas &, const ui::node::Color &) {
                           CommonMenuMes1.auto_pos = MES_POS_CENTRE;
                           MenuTextureReload(CommonMenuMes1.tex_block);
                           CommonMenuMes1.Step();
                           CommonMenuMes1.DrawMesWin();
                       }));
            break;
        }
        default: {
            if (WepMenu.state == WEP_STATE_SCRAP_CONFIRM) {
                SetWeaponPrompt(values, "discard.", PromptPlace("discard", "box"), PromptPlace("discard", "answers"), LocalizeText("weaponmenu.discard.confirm", "Throw away this weapon?"));
            }

            values.Set("has_cursor", true);
            SetCursorFrame(values, "cursor.frame.", frame.x, frame.y, static_cast<int>(frame.w), static_cast<int>(frame.h),
                           WepMenu.mode == WEP_MENU_LIST ? 1 : 0, StayTex, 0x80);
            SetCursorHand(values, "cursor.hand.", static_cast<int>(SysCur[0]), static_cast<int>(SysCur[1]), cursor_alpha >= 0x80 ? 0 : 1, cursor_alpha);
            break;
        }
    }

    DrawGameScreen(screen);
    setbilinear(0);
}

} // namespace dc::battlemenu
