// Retail's trees (game/menu_tree.hpp) drawn on a canvas a control sets while it draws the game's text, with a canvas that records.

#include <gtest/gtest.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "battle_globals.hpp"
#include "battlemenu.hpp"
#include "btactstatus.hpp"
#include "character.hpp"
#include "clsmes.hpp"
#include "collisiondata.hpp"
#include "dungeonmap.hpp"
#include "ebattle.hpp"
#include "editatra.hpp"
#include "editloop.hpp"
#include "editloop3.hpp"
#include "editmenu.hpp"
#include "editpartsdata.hpp"
#include "editpartsinfo.hpp"
#include "hitvalue.hpp"
#include "itemdata.hpp"
#include "mainselect.hpp"
#include "memcard.hpp"
#include "memorycardaccess.hpp"
#include "menu_draw.hpp"
#include "menu_dungeon.hpp"
#include "menu_inventory.hpp"
#include "menu_manual.hpp"
#include "menuetc.hpp"
#include "menu_misc.hpp"
#include "menu_save.hpp"
#include "menu_tree.hpp"
#include "mglib.hpp"
#include "monstorunit.hpp"
#include "randomitem.hpp"
#include "savedata.hpp"
#include "item/host.hpp"
#include "localize/localize.hpp"
#include "save/save_slots.hpp"
#include "shot_freefuncs.hpp"
#include "dun/gameloop.hpp"
#include "texture.hpp"
#include "title/scfader.hpp"
#include "title/sprite.hpp"
#include "title/title.hpp"
#include "title/title_tree.hpp"
#include "userstatus.hpp"
#include "render/draw2d.hpp"
#include "text/caption_text.hpp"
#include "text/textwipe.hpp"
#include "ui/framework/widgets.hpp"
#include "ui/menu_pointer.hpp"
#include "ui/node/retail.hpp"
#include "ui/node/scene_document.hpp"

// The scenes' parts drawn alone, each from its shipped document, as the parity tests below draw them beside the old code and as pieces of it.
namespace dc::game {
extern PERSONAL_BOARD *PerBoardPt; // menu_draw.cpp

namespace {

using ui::node::ScreenValues;

ui::node::GameScreen &PartScreen(const char *id) {
    static std::map<std::string, std::unique_ptr<ui::node::GameScreen>> screens;
    std::unique_ptr<ui::node::GameScreen>                              &screen = screens[id];
    if (screen == nullptr) {
        screen = std::make_unique<ui::node::GameScreen>(id);
    }
    return *screen;
}

// A part with the values it has now, drawn later in its tree.
void AddPart(ui::node::Control &parent, const char *id, const std::function<void(ScreenValues &)> &fill) {
    ScreenValues now;
    fill(now);
    AddGameScreen(parent, PartScreen(id), [now = std::move(now)](ScreenValues &values) { values = now; });
}

void SetPartPlace(ScreenValues &values, int x, int y, int alpha) {
    values.Set("position", ui::node::Vec2{static_cast<float>(x), static_cast<float>(y)});
    values.Set("alpha", static_cast<double>(MenuAlpha(alpha)));
}

void AddPersonalBoardCells(ui::node::Control &parent, int mark, int x, int y, int top, int bottom, CTexture *texture, int alpha) {
    AddPart(parent, "game:board_cells", [&](ScreenValues &values) { SetBoardCells(values, "", 0, 0, mark, x, y, top, bottom, texture, alpha); });
}

void AddPersonalBoardTag(ui::node::Control &parent, int tag, int x, int y, CTexture *texture, int shift, int alpha) {
    if (PerBoardPt->menu_kind == PERSONAL_BOARD_WEAPON_ATTACH || PerBoardPt->menu_kind == PERSONAL_BOARD_ITEM) {
        AddPart(parent, "game:board_tabs", [&](ScreenValues &values) { SetTabs(values, "", tag, x, y, texture, shift, alpha); });
    } else if (PerBoardPt->menu_kind == PERSONAL_BOARD_ATLA && VillageBar != nullptr) {
        AddPart(parent, "game:village_tabs", [&](ScreenValues &values) { SetVillageTabs(values, "", tag, x, y, alpha); });
    }
}

void AddPersonalBoardFrame(ui::node::Control &parent, int x, int y, CTexture *texture, int alpha) {
    AddPart(parent, "game:board_frame", [&](ScreenValues &values) { SetBoardPart(values, "", x, y, texture, alpha); });
}

void AddPersonalBoardScrollBar(ui::node::Control &parent, int count, int x, int y, float &scroll, unsigned char top_row, CTexture *texture, int alpha) {
    AddPart(parent, "game:board_scroll_bar", [&](ScreenValues &values) { SetBoardScrollBar(values, "", count, x, y, 0, scroll, top_row, texture, alpha); });
}

void AddPersonalBoardIcons(ui::node::Control &parent, int page, int count, int x, int y, int top, int bottom, int alpha) {
    AddPart(parent, "game:board_icons", [&](ScreenValues &values) { SetBoardIcons(values, "", 0, 0, page, count, x, y, top, bottom, alpha); });
}

void AddPersonalBoardCount(ui::node::Control &parent, int num, int x, int y, CTexture *texture, int alpha) {
    AddPart(parent, "game:board_count", [&](ScreenValues &values) { SetBoardCount(values, "", num, x, y, texture, alpha); });
}

void PersonalBoardDrawWaku(int x, int y, CTexture *texture, int alpha) {
    DrawMenuTree([&](ui::node::Control &parent) { AddPersonalBoardFrame(parent, x, y, texture, alpha); });
}

void PersonalBoardTagDraw(int tag, int x, int y, CTexture *texture, int shift, int alpha) {
    DrawMenuTree([&](ui::node::Control &parent) { AddPersonalBoardTag(parent, tag, x, y, texture, shift, alpha); });
}

void PersonalBoardScrlBarDraw(int count, int x, int y, float &scroll, unsigned char top_row, CTexture *texture, int alpha) {
    DrawMenuTree([&](ui::node::Control &parent) { AddPersonalBoardScrollBar(parent, count, x, y, scroll, top_row, texture, alpha); });
}

void PersonalBoardMaxDraw(int num, int x, int y, CTexture *texture, int alpha) {
    DrawMenuTree([&](ui::node::Control &parent) { AddPersonalBoardCount(parent, num, x, y, texture, alpha); });
}

void DrawItemBoard(int x, int y, int cells_x, int row_y, int page, int alpha) {
    ui::node::GameScreen &screen = PartScreen("game:item_board");
    screen.Values().Set("position", ui::node::Vec2{static_cast<float>(x), static_cast<float>(y)});
    SetItemBoard(screen.Values(), "", x, y, cells_x, row_y, page, alpha);
    DrawGameScreen(screen);
}

void DrawPersonalBoard(int x, int y, int board_mode, int alpha, int) {
    ui::node::GameScreen &screen = PartScreen("game:item_board");
    screen.Values().Set("position", ui::node::Vec2{static_cast<float>(x), static_cast<float>(y)});
    SetPersonalBoard(screen.Values(), "", x, y, board_mode, alpha);
    DrawGameScreen(screen);
}

void CommonTrushDraw(int x, int y, int alpha) {
    ui::node::GameScreen &screen = PartScreen("game:trash_can");
    SetPartPlace(screen.Values(), x, y, alpha);
    SetCommonTrush(screen.Values(), "");
    DrawGameScreen(screen);
}

void AddCommonMoneyBoard(ui::node::Control &parent, int x, int y, int money, int alpha) {
    AddPart(parent, "game:money_board", [&](ScreenValues &values) {
        SetPartPlace(values, x, y, alpha);
        SetCommonMoneyBoard(values, "", money);
    });
}

void CommonMoneyBoardDraw(int x, int y, int money, int alpha) {
    DrawMenuTree([&](ui::node::Control &parent) { AddCommonMoneyBoard(parent, x, y, money, alpha); });
}

void DrawMenuVibeItem(int x, int y, int offset_x, int offset_y, int) {
    ui::node::GameScreen &screen = PartScreen("game:held_item");
    if (SetHeldItem(screen.Values(), "", x, y, offset_x, offset_y)) {
        DrawGameScreen(screen);
    }
}

void AddMenuAttachNumber(ui::node::Control &parent, int x, int y, int top, int bottom, int item_no, int value, int alpha) {
    AddPart(parent, "game:item_mark", [&](ScreenValues &values) {
        SetPartPlace(values, x, y, alpha);
        SetItemMark(values, "", item_no, y, top, bottom, alpha, value);
    });
}

void AddAtraBuildNum(ui::node::Control &parent, EDITPARTS_INFO *info, int x, int y, int alpha) {
    AddPart(parent, "game:build_count", [&](ScreenValues &values) {
        SetPartPlace(values, x, y, alpha);
        SetBuildCount(values, "", *info, alpha);
    });
}

void AddStatusNumberNowAndMax(ui::node::Control &parent, int now, int max, int x, int y, int alpha) {
    AddPart(parent, "game:now_and_max", [&](ScreenValues &values) {
        SetPartPlace(values, x, y, alpha);
        SetNowAndMax(values, "", now, max);
    });
}

void CharaStatusMsgDraw(int x, int y, int chara, int per_member, int alpha) {
    const StatusBadge badge = NextStatusBadge(y, chara, per_member);
    if (badge.icon < 0) {
        return;
    }
    ui::node::GameScreen &screen = PartScreen("game:status_badge");
    SetPartPlace(screen.Values(), x, badge.y, alpha);
    SetStatusBadge(screen.Values(), "", badge.icon);
    DrawGameScreen(screen);
}

void DrawBtlMenuLRCursor(int x, int y, int width, int alpha) {
    ui::node::GameScreen &screen = PartScreen("game:page_arrows");
    SetPageArrows(screen.Values(), "", y, width);
    const auto bobbed = std::get<ui::node::Vec2>(*screen.Values().Get("position"));
    SetPartPlace(screen.Values(), x, y + static_cast<int>(bobbed.y), alpha);
    DrawGameScreen(screen);
}

void AddDngYesNoDialog(ui::node::Control &parent, int x, int y, int alpha) {
    AddPart(parent, "game:yes_no", [&](ScreenValues &values) {
        SetPartPlace(values, x, y, alpha);
        SetYesNo(values, "");
    });
}

void DrawMainMenuIcon(int x, int y, int icon, int selected, int bright, int alpha) {
    ui::node::GameScreen &screen = PartScreen("game:menu_icon");
    if (SetMenuIcon(screen.Values(), "", x, y, icon, selected, bright, alpha)) {
        DrawGameScreen(screen);
    }
}

void MenuHelpWinDraw2(int x, int y, float width, float height, int alpha) {
    ui::node::GameScreen &screen = PartScreen("game:help_window");
    SetHelpWindowPixels(screen.Values(), "", x, y, static_cast<int>(width), static_cast<int>(height), alpha);
    DrawGameScreen(screen);
}

} // namespace
} // namespace dc::game

namespace dc::game {
namespace {

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wwritable-strings"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-value"
// The item menu's member panel as it was drawn before its document, its function word for word: a tree of retail's calls. Shadowed: the
// game's own steps (the model, its motion, the name), each a mark here, and the badge, where it stands before it bobs.
struct RetailMemberPanel {
    static void MenuCharaPolyDraw() {}

    static void AddMenuDraw(ui::node::Control &parent, const std::function<void()> &) {
        parent.Add<ui::node::Control>().draw.Connect(
            [](ui::node::Canvas &canvas, const ui::node::Color &) { canvas.DrawRectBox({1.0f, 2.0f, 3.0f, 4.0f}, {}); });
    }

    static void AddCharaStatusMsg(ui::node::Control &parent, int x, int y, int chara, int, int alpha) {
        if (BtlMenuStatusPt->hp[chara] <= 0) {
            AddMenuSprite(parent, BtStatus, CRect_i_(x, y, 0x44, 0x23), CRect_i_(0x78, 0x14, 0x44, 0x24)).modulate.a = MenuAlpha(alpha);
        } else if (BtlMenuStatusPt->ailments[chara] != 0) {
            AddMenuSprite(parent, BtStatus, CRect_i_(x, y, 0x44, 0x23), CRect_i_(0xBC, 0x38, 0x44, 0x24)).modulate.a = MenuAlpha(alpha);
        }
    }

    static void AddItemMenuCharaStatus(ui::node::Control &parent, int x, int y, int chara, int alpha) {
        int draw_x = 0;
        int draw_y = 0;

        if (CharaStatus != nullptr) {
            AddMenuReload(parent, ItemMenuWeaponIconReadBlock);
            AddMenuSprite(parent, CharaStatus, CRect_i_(x, y + 1, 0xFC, 0x85), CRect_i_(0, 0x50, 0xFC, 0x86)).modulate.a = MenuAlpha(alpha);
            int  level = BtlMenuStatusPt->defense[chara];
            RECT number_rect = {0x100, 0x60, 0xC, 0xE};
            AddMenuNumber(parent, level, x + 0x64, y + 0x24, CharaStatus, number_rect, 1, alpha);

            if (MenuExTextureReadFlag == MENU_EX_TEX_READY && chara < BtlMenuStatusPt->party_size) {
                AddMenuReload(parent, MenuExtendReadBlock);
                // The party member's model stays the 3D renderer's.
                AddMenuDraw(parent, [x, alpha] {
                    MGSetWindowRect(CRect_i_(x + 0x82, 0x5D, 0x76, 0x3F));
                    MenuPolygonDraw(alpha, MenuCharaPolyDraw);
                    MGSetWindowRect();
                });
                spRGBA top;
                spRGBA bottom;
                top.r = top.g = top.b = bottom.r = bottom.g = bottom.b = 0x80;
                top.a = 0;
                bottom.a = alpha;
                AddMenuReload(parent, ItemMenuWeaponIconReadBlock);
                draw_x = x + 0x7E;
                draw_y = y + 0x6E;
                AddMenuSprite(parent, CharaStatus, CRect_i_(draw_x, draw_y + 1, 0x7E, 0x17), CRect_i_(0x7E, 0xBE, 0x7E, 0x18)).shade =
                    ui::node::Corners::Vertical(MenuColour(top), MenuColour(bottom));
            }

            AddMenuReload(parent, BtlMenuReadBlock);
            draw_x = x + 0x6E;
            draw_y = y + 0x14;
            AddCharaStatusMsg(parent, draw_x, draw_y, chara, 0, alpha);
            CDngStatusData *status = BtlMenuStatusPt;
            int             hp = status->hp[chara];
            int             max_hp = status->max_hp[chara];

            if (max_hp <= 0) {
                max_hp = 1;
            }

            WEAPON_HAVE *weapon = nullptr;
            int          slot = status->equipped_weapon_slot[chara];

            if (slot < 0) {
                weapon = &ItemMenuMode.board.weapon;
            } else {
                WEAPON_HAVE *row = status->chara_weapons[chara];
                weapon = &row[slot];
            }

            float durability = 0.0f;
            float durability_max = durability = 0.0f;

            if (weapon != nullptr) {
                durability = weapon->durability_f;
                durability_max = weapon->durability;
            }

            if (durability_max < 0.0f) {
                durability_max = 1.0f;
            }

            AddMenuReload(parent, ItemMenuWeaponIconReadBlock);
            int      hp_width = max_hp * 153 / 200;
            int      durability_width = 153.0f * durability_max / 99.0f;
            CRect_i_ bar_src(0x154, 0, 4, 0x10);
            draw_y = y + 0x41;
            AddMenuSprite(parent, CharaStatus, CRect_i_(x + 0x22, draw_y, hp_width, 0x10), bar_src).modulate.a = MenuAlpha(alpha);
            AddMenuSprite(parent, CharaStatus, CRect_i_(x + 0x1A + hp_width, draw_y, 0xA, 0x10), CRect_i_(0x154, 0, 0xA, 0x10)).modulate.a = MenuAlpha(alpha);
            draw_y = y + 0x51;
            AddMenuSprite(parent, CharaStatus, CRect_i_(x + 0x22, draw_y, durability_width, 0x10), bar_src).modulate.a = MenuAlpha(alpha);
            AddMenuSprite(parent, CharaStatus, CRect_i_(x + 0x1A + durability_width, draw_y, 0xA, 0x10), CRect_i_(0x158, 0, 0xA, 0x10)).modulate.a = MenuAlpha(alpha);
            float thirst_value = BtlMenuStatusPt->water_max[chara];
            int   thirst = thirst_value / 10.0f;
            draw_x = x + 0x1E;
            draw_y = y + 0x62;

            for (int i = 0; i < thirst - 1; i++) {
                AddMenuSprite(parent, CharaStatus, CRect_i_(draw_x, draw_y + 2, 0x12, 0x15), CRect_i_(0x154, 0x10, 0x12, 0x14)).modulate.a = MenuAlpha(alpha);
                draw_x += 0x12;
            }

            AddMenuSprite(parent, CharaStatus, CRect_i_(draw_x, draw_y + 2, 0x18, 0x15), CRect_i_(0x166, 0x10, 0x18, 0x14)).modulate.a = MenuAlpha(alpha);
            draw_x = x + 0x1F;
            draw_y = y + 0x47;
            float hp_fill = static_cast<float>(hp_width * hp) / static_cast<float>(max_hp);
            int   color = 0;
            float low_hp = 0.3f * static_cast<float>(max_hp);

            if (static_cast<float>(hp) < low_hp) {
                color++;
            }

            if (static_cast<float>(hp) < 0.15f * static_cast<float>(max_hp)) {
                color++;
            }

            GRADATION_COLOR_INFO2 *info = GetGradationColorInfo2(color + 0x16);
            GRADATION_COLOR_INFO2  gradation{};
            memcpy(&gradation, info, sizeof(gradation));
            gradation.colors[3].a = alpha;
            gradation.colors[2].a = alpha;
            gradation.colors[1].a = alpha;
            gradation.colors[0].a = alpha;
            AddMenuGradation(parent, CRect_i_(draw_x, draw_y - 1, static_cast<int>(hp_fill), 6), info->colors[0], info->colors[1], info->colors[2], info->colors[3]);
            int values[2] = {hp, max_hp};
            draw_x = x + 0x3C + hp_width;
            draw_y = y + 0x47;
            AddStatusNumberNowAndMax(parent, values[0], values[1], draw_x, draw_y, alpha);
            // The model's motion changes where retail changed it, after the model drew this frame.
            AddMenuDraw(parent, [hp_fill, low_hp] {
                const int motion = hp_fill < low_hp ? 1 : 0;

                if (motion != MenuCharaFrame.motion_no) {
                    MenuCharaFrame.SetMotion(motion, 0);
                }
            });

            draw_x = x + 0x1F;
            draw_y = y + 0x56;
            hp_fill = static_cast<float>(durability_width) * durability / durability_max;
            int durability_color = 0;

            if (durability < 0.3f * durability_max) {
                durability_color = 0x1A;
            } else {
                durability_color = 0x19;
            }

            info = GetGradationColorInfo2(0x19);
            memcpy(&gradation, info, sizeof(gradation));
            gradation.colors[3].a = alpha;
            gradation.colors[2].a = alpha;
            gradation.colors[1].a = alpha;
            gradation.colors[0].a = alpha;
            AddMenuGradation(parent, CRect_i_(draw_x, draw_y, static_cast<int>(hp_fill), 6), gradation.colors[0], gradation.colors[1], gradation.colors[2], gradation.colors[3]);
            draw_x = x + 0x3C + durability_width;
            draw_y = y + 0x57;
            values[0] = GetDispVolumeForFloat(durability);
            values[1] = static_cast<int>(durability_max);
            AddStatusNumberNowAndMax(parent, values[0], values[1], draw_x, draw_y, alpha);
            draw_x = x + 0x20;
            draw_y = y + 0x60;
            int drops = static_cast<int>(BtlMenuStatusPt->water_now[chara]) / 10;

            for (int i = 0; i < drops; i++) {
                AddMenuSprite(parent, CharaStatus, CRect_i_(draw_x, draw_y, 0x10, 0x14), CRect_i_(0x128, 0x2C, 0x10, 0x14)).modulate.a = MenuAlpha(alpha);
                draw_x += 0x12;
            }

            drops = static_cast<int>(BtlMenuStatusPt->water_now[chara]) % 10;

            if (drops != 0) {
                AddMenuSprite(parent, CharaStatus, CRect_i_(draw_x, draw_y, 0x10, 0x14), CRect_i_(0x128 + (3 - static_cast<int>(drops / 2.5f)) * 0x10, 0x2C, 0x10, 0x14)).modulate.a = MenuAlpha(alpha);
            }

            draw_y = y - 0x14;
            int party_size = BtlMenuStatusPt->party_size;
            int tab = 0;
            int i = 0;
            int after = 0;
            int tex_x = 0;
            int tex_y = 0;

            for (; i <= party_size; i++) {
                if (tab == chara) {
                    if (after != 0) {
                        draw_x = x + 0x10 + chara * 0xC;
                        AddMenuSprite(parent, CharaStatus, CRect_i_(draw_x, draw_y - 1, 0x20, 0x1B), CRect_i_(0, 0xD8, 0x20, 0x1C)).modulate.a = MenuAlpha(alpha);
                        AddMenuSprite(parent, CharaStatus, CRect_i_(draw_x + 0x20, draw_y - 1, 0x5E, 0x1B), CRect_i_(0x20, 0xD8, 0x4A, 0x1C)).modulate.a = MenuAlpha(alpha);
                        AddMenuSprite(parent, CharaStatus, CRect_i_(draw_x + 0x7E, draw_y - 1, 0x20, 0x1B), CRect_i_(0x6A, 0xD8, 0x20, 0x1C)).modulate.a = MenuAlpha(alpha);
                    } else {
                        after = 1;
                        tab = party_size - 1;
                    }
                } else {
                    draw_x = tab * 0xC + (x + 0x10 + after * 0x69);
                    draw_y = y - 0x14;
                    tex_y = 0xD8;

                    if (after == 0) {
                        tex_x = 0xA6;
                        tab++;
                    } else {
                        tex_x = 0x8A;
                        tab--;

                        if (GetMenuLangFlag() > LANG_JAPANESE) {
                            draw_x += 0x14;
                        }
                    }

                    AddMenuSprite(parent, CharaStatus, CRect_i_(draw_x, draw_y + 2, 0x1C, 0x13), CRect_i_(tex_x, tex_y, 0x1C, 0x14)).modulate.a = MenuAlpha(alpha);
                }
            }

            int item_no = weapon->item_no;
            draw_x = x + 0x16;
            draw_y = y + 0x10;
            RetCTex(item_no, tex_x, tex_y);
            // A custom weapon's own picture (at 0, 0 as RetCTex answered), else the sheet by its name, as retail looks it up.
            CTexture *custom = CustomIconTexture(item_no);
            CTexture *icon = custom != nullptr ? custom : TexManager.GetTexture("wepicon", -1);

            if (icon != nullptr && item_no >= ITEM_WEAPON_START) {
                AddMenuReload(parent, ItemMenuWeaponIconReadBlock);
                WEAPON_HAVE total;
                WeaponAllValueSet(weapon, &total, 0);
                AddMenuSprite(parent, icon, CRect_i_(draw_x, draw_y, 0x20, 0x20), CRect_i_(tex_x, tex_y, 0x20, 0x20)).modulate.a = MenuAlpha(alpha);
                AddMenuNumber(parent, total.attack, draw_x + 0x20, draw_y + 0x14, CharaStatus, number_rect, 1, alpha);
            }

            // The member's name stays the game's message until message windows are on the framework.
            AddMenuDraw(parent, [x, y, chara, alpha] {
            MenuTextureReload(CommonMenuMes3.tex_block);
            int mes_no = chara + 0xC2;

            if (CommonMenuMes3.mes_made != mes_no) {
                CommonMenuMes3.MakeMesWin(mes_no);
            }

            int name_length = GetMsgLengthCharaName(chara);
            CommonMenuMes3.edge_alpha = alpha;
            CommonMenuMes3.stay_frame = false;
            s8  char_width[7] = {8, 6, 6, 6, 6, 6, 6};
            s8  name_offset[7] = {0, 6, 6, 6, 6, 6, 6};
            int lang = BtlMenuNowLang;
            DrawMenuClsMes(&CommonMenuMes3, x + 0x5A + chara * 0xC - name_length * char_width[lang] + name_offset[lang], y - 0x12);
            });
        }
    }
};

// The menus' cursor, the item it holds and the arrows to where that may go, as they were drawn before their documents, word for word.
namespace node = ui::node;
using ui::MenuPointerHand;

struct RetailCursor {
    static void AddObjectVibe(ui::node::Control &parent, int x, int y, CTexture *texture, CRect_i_ src_rect, unsigned char alpha, int flag) {
        float    dest_x = static_cast<float>(x) + 7.0f * cosf(0.08055365830659866f * static_cast<float>(CursorVibeCnt));
        float    dest_y = static_cast<float>(y) + 5.0f * sinf(0.1163552850484848f * static_cast<float>(CursorVibeCnt));
        CRect_i_ dest_rect(static_cast<s32>(dest_x), static_cast<s32>(dest_y), src_rect.width, src_rect.height);
        AddMenuSpriteColoured(parent, texture, dest_rect, src_rect, alpha, alpha, alpha, flag);
    }

    static void DrawObjectVibe(int x, int y, CTexture *texture, CRect_i_ src_rect, unsigned char alpha, int flag) {
        DrawMenuTree([&](ui::node::Control &parent) { AddObjectVibe(parent, x, y, texture, src_rect, alpha, flag); });
    }

    static void AddMenuObjectVibe(ui::node::Control &parent, int x, int y, int shadow, int icon_u) {
        CTexture *texture = TexManager.GetTexture(AtoraVibeTextureName, -1);
        CRect_i_  src(icon_u, 0x28, 0x20, 0x20);
        float     pointer_x = 0.0f;
        float     pointer_y = 0.0f;

        if (MenuPointerHand(pointer_x, pointer_y)) {
            CRect_i_ dest(static_cast<int>(pointer_x), static_cast<int>(pointer_y), src.width, src.height);

            if (shadow != 0) {
                AddMenuSpriteColoured(parent, texture, CRect_i_(dest.x + 5, dest.y + 3, src.width, src.height), src, 0, 0, 0, 100);
            }

            AddMenuSpriteColoured(parent, texture, dest, src, 0x80, 0x80, 0x80, 0x80);
            return;
        }

        if (shadow != 0) {
            AddObjectVibe(parent, x + 5, y + 3, texture, src, 0, 100);
        }

        AddObjectVibe(parent, x, y, texture, src, 0x80, 0x80);
    }

    static void AddMenuWaku(ui::node::Control &parent, float x, float y, int width, int height, int type, CTexture *texture, int alpha) {
        if (texture != nullptr) {
            static int MenuWakuCnt = 0;

            float                     offset = 0.2f * MenuWakuCnt;
            int                       left = x + offset;
            int                       top = y + offset;
            int                       right = (x + width) - offset;
            int                       bottom = (y + height) - offset;
            const std::array<RECT, 2> corner = {
                {{74, 72, 16, 16}, {106, 72, 27, 24}}
            };
            const RECT &src = corner[type];
            AddMenuSprite(parent, texture, CRect_i_(left, top, src.width, src.height), CRect_i_(src.x, src.y, src.width, src.height)).modulate.a = MenuAlpha(alpha);
            AddMenuSprite(parent, texture, CRect_i_(right, top, src.width, src.height), CRect_i_(src.x + src.width, src.y, src.width, src.height)).modulate.a = MenuAlpha(alpha);
            AddMenuSprite(parent, texture, CRect_i_(left, bottom, src.width, src.height), CRect_i_(src.x, src.y + src.height, src.width, src.height)).modulate.a = MenuAlpha(alpha);
            AddMenuSprite(parent, texture, CRect_i_(right, bottom, src.width, src.height), CRect_i_(src.x + src.width, src.y + src.height, src.width, src.height)).modulate.a = MenuAlpha(alpha);
            MenuWakuCnt++;

            if (MenuWakuCnt < 0 || MenuWakuCnt >= 30) {
                MenuWakuCnt = 0;
            }
        }
    }

    static void AddAttachNumberOrWeapon(node::Control &parent, int x, int y, int top, int bottom, int item_no, int value, int alpha, int vibe) {
        int u = 0;
        int v = 0;

        TexManager.GetTexture("wepicon", -1);

        if (0 < value && item::AttachmentRoll(item_no) >= 0) {
            const int number_x = x + 12;
            int       draw_y = y + 10;
            u = (value - 1) * 0x12 + 0x84;
            v = 0xB0;
            int height = 0x14;
            MenuTextureClip(draw_y, v, height, top, bottom - 2);

            if (draw_y < bottom) {
                const CRect_i_ source(u, v, 0x12, height);

                parent.Add<node::Control>().draw.Connect(
                    [number_x, draw_y, source](node::Canvas &, const node::Color &) { DrawObjectVibe(number_x, draw_y, StayTex, source, 0x80, 0x80); });
            }
        }

        if (item_no == ITEM_ATTACH_SYNTHESIS_SPHERE) {
            CTexture *texture = RetCTex(static_cast<s16>(value), u, v);

            if (texture != nullptr) {
                int height = 0x20;
                int draw_y = y;
                MenuTextureClip(draw_y, v, height, top, bottom);
                const CRect_i_ source(u, v, 0x20, height);

                parent.Add<node::Control>().draw.Connect(
                    [x, draw_y, texture, source](node::Canvas &, const node::Color &) { DrawObjectVibe(x, draw_y, texture, source, 0x80, 0x80); });
            }
        }
    }

    static void DrawAttachNumberOrWeapon(int x, int y, int top, int bottom, int item_no, int value, int alpha, int vibe) {
        DrawMenuTree([&](node::Control &parent) { AddAttachNumberOrWeapon(parent, x, y, top, bottom, item_no, value, alpha, vibe); });
    }

    static void DrawMenuVibeItem(int x, int y, int offset_x, int offset_y, [[maybe_unused]] int alpha) {
        float pointer_x = 0.0f;
        float pointer_y = 0.0f;

        if (MenuPointerHand(pointer_x, pointer_y)) {
            x = static_cast<int>(pointer_x);
            y = static_cast<int>(pointer_y);
        }

        int       item_x = x + offset_x;
        int       item_y = y + offset_y;
        s16       item_no = PerBoardPt->held_item.item_no;
        CRect_i_  shadow(0x80, 0x28, 0x20, 0x20);
        int       u = 0;
        int       v = 0;
        CTexture *texture = RetCTex(item_no, u, v);

        if (texture != nullptr) {
            DrawObjectVibe(x + 4, y + 2, TexManager.GetTexture(const_cast<char *>("StayTex"), -1), shadow, 0, 0x50);
            CRect_i_ source(u, v, 0x20, 0x20);
            DrawObjectVibe(item_x + 4, item_y + 2, texture, source, 0, 0x50);
            DrawObjectVibe(item_x, item_y, texture, source, 0x80, 0x80);
            int number = GetAttachVolumeForMsg(&PerBoardPt->held_attach);

            if (item_no == ITEM_ATTACH_SYNTHESIS_SPHERE) {
                number = PerBoardPt->held_attach.sphere_weapon_no;
            }

            DrawAttachNumberOrWeapon(item_x, item_y, 0, 0x280, item_no, number, 0x80, 1);
        }
    }

    static void ItemNaviCursor(int item_no) {
        s8         shown[3] = {0, 0, 0};
        ITEM_DATA *data = GetItemData(item_no);

        if (data == nullptr) {
            return;
        }

        switch (data->sort_key) {
            case ITEM_SORT_FOOD:
                shown[0] = 1;

                if (item_no >= ITEM_REGULAR_WATER && item_no <= ITEM_CHEESE) {
                    shown[1] = 1;
                }

                if (item_no == ITEM_MELLOW_BANANA) {
                    shown[1] = 1;
                }

                break;
            case ITEM_SORT_POWDER:
                if (static_cast<u32>(item_no - ITEM_REPAIR_POWDER) < 2) {
                    shown[2] = 1;
                }

                if (item_no == ITEM_REVIVAL_POWDER) {
                    shown[1] = 1;
                    int             chara = ItemMenuMode.chara;
                    CDngStatusData *status = BtlMenuStatusPt;

                    if (static_cast<float>(status->hp[chara]) <= 0.0f) {
                        shown[0] = 1;
                    }
                }

                break;
            case ITEM_SORT_THROW:
                shown[1] = 1;

                if (BtlMenuMode == BATTLE_MENU_MODE_DUNGEON && item_no >= ITEM_THROBBING_CHERRY && item_no < ITEM_MEDUSA_POWDER && item_no != ITEM_BOMB_NUTS) {
                    shown[0] = 1;
                }

                break;
            default:
                if (item_no == ITEM_DRAN_S_FEATHER) {
                    shown[1] = 1;
                }

                break;
        }

        static int ct = 0;
        s16        pos[3][2] = {
            {0x104, 0xAC},
            {0x10C, 0x46},
            {0x64,  0xAA}
        };
        ct++;

        for (int i = 0; i < 3; i++) {
            if (shown[i] != 0 && ct % 60 < 30) {
                int      px = pos[i][0];
                int      py = pos[i][1];
                CRect_i_ texel(0xD8, 0, 0x28, 0x14);

                DrawMenuTree([&](ui::node::Control &parent) {
                    for (int j = 0; j < 2; j++, py -= 0x14, texel.x -= 0x28) {
                        AddMenuSprite(parent, BtStatus, CRect_i_(px, py, texel.width, texel.height), texel);
                    }
                });
            }
        }

        if (ct >= 0x3C) {
            ct = 0;
        }
    }
};

// The menus' windows and what the party must throw away, as they were drawn before their documents, word for word. Shadowed: the message's
// step, a mark here.
struct RetailWindows {
    static void AddMenuDraw(ui::node::Control &parent, const std::function<void()> &) {
        parent.Add<ui::node::Control>().draw.Connect(
            [](ui::node::Canvas &canvas, const ui::node::Color &) { canvas.DrawRectBox({1.0f, 2.0f, 3.0f, 4.0f}, {}); });
    }

    static void AddHelpWinPieces(ui::node::Control &parent, int x, int y, int middle_width, int middle_height, int alpha, int u, int v, CTexture *texture) {
        int middle_y = y + 22;
        int bottom_y = middle_y + middle_height;

        if (texture == nullptr) {
            return;
        }

        const auto piece = [&](const CRect_i_ &dest, const CRect_i_ &source) {
            AddMenuSprite(parent, texture, dest, source).modulate.a = MenuAlpha((alpha * 100) >> 7);
        };
        piece(CRect_i_(x, y, 24, 22), CRect_i_(u, v, 24, 22));
        piece(CRect_i_(x, middle_y, 24, middle_height), CRect_i_(u, v + 22, 24, 20));
        piece(CRect_i_(x, bottom_y, 24, 22), CRect_i_(u, v + 42, 24, 22));
        x += 24;
        piece(CRect_i_(x, y, middle_width, 22), CRect_i_(u + 22, v, 16, 22));
        piece(CRect_i_(x, middle_y, middle_width, middle_height), CRect_i_(u + 22, v + 22, 16, 20));
        piece(CRect_i_(x, bottom_y, middle_width, 22), CRect_i_(u + 22, v + 42, 16, 22));
        x += middle_width;
        piece(CRect_i_(x, y, 24, 22), CRect_i_(u + 38, v, 24, 22));
        piece(CRect_i_(x, middle_y, 24, middle_height), CRect_i_(u + 38, v + 22, 24, 20));
        piece(CRect_i_(x, bottom_y, 24, 22), CRect_i_(u + 38, v + 42, 24, 22));
    }

    static void AddMesStayFrame(ui::node::Control &parent, int x, int y, int width, int height, int shade, int u, int v, CTexture *texture) {
        int bar_width = width < 0x20 ? 0 : width - 0x20;
        int bar_height = height < 0x1C ? 0 : height - 0x1C;

        const int  alpha = (shade * 100) >> 7;
        const auto piece = [&](const CRect_i_ &dest, const CRect_i_ &source) { AddMenuSpritePlain(parent, texture, dest, source, alpha); };

        piece(CRect_i_(x, y, 0x10, 0xE), CRect_i_(u, v, 0x10, 0xE));
        piece(CRect_i_(x, y + 0xE, 0x10, bar_height), CRect_i_(u, v + 0xE, 0x10, 0x24));
        piece(CRect_i_(x, bar_height + (y + 0xE), 0x10, 0xE), CRect_i_(u, v + 0x32, 0x10, 0xE));
        piece(CRect_i_(x + 0x10, y, bar_width, 0xE), CRect_i_(u + 0x10, v, 0x20, 0xE));
        piece(CRect_i_(x + 0x10, y + 0xE, bar_width, bar_height), CRect_i_(u + 0x10, v + 0xE, 0x20, 0x24));
        piece(CRect_i_(x + 0x10, bar_height + (y + 0xE), bar_width, 0xE), CRect_i_(u + 0x10, v + 0x32, 0x20, 0xE));
        piece(CRect_i_(bar_width + (x + 0x10), y, 0x10, 0xE), CRect_i_(u + 0x30, v, 0x10, 0xE));
        piece(CRect_i_(bar_width + (x + 0x10), y + 0xE, 0x10, bar_height), CRect_i_(u + 0x30, v + 0xE, 0x10, 0x24));
        piece(CRect_i_(bar_width + (x + 0x10), bar_height + (y + 0xE), 0x10, 0xE), CRect_i_(u + 0x30, v + 0x32, 0x10, 0xE));
    }

    static void AddTrushItem(ui::node::Control &parent) {
        int items[7];
        int values[7];

        for (int i = 0; i < 7; i++) {
            items[i] = 0;
            values[i] = 0;
        }

        if (CheckItemThrow(items, values) == 0 && ItemMenuMode.overflow == 0) {
            return;
        }

        int page = ItemMenuMode.board.page;
        int count[3] = {3, 1, 3};
        int first[3] = {0, 3, 4};
        int entry = first[page];
        int y = 0x7E;
        AddMenuReload(parent, ItemMenuWeaponIconReadBlock);
        static int ncnt = 0;
        int        bright = static_cast<int>(112.0f + 48.0f * sinf(PI * static_cast<float>(ncnt - 0x3C) / 60.0f));

        for (int i = 0; i < 3; i++) {
            if ((ItemMenuMode.overflow_pages & (1 << (i + 1))) && page == i) {
                for (int j = 0; j < ItemMenuMode.overflow_count[i]; j++, entry++) {
                    ui::node::TextureRect &slot = AddMenuSprite(parent, CharaStatus, CRect_i_(0x138, y, 0x2A, 0x29), CRect_i_(0xC2, 0xD6, 0x2A, 0x2A));
                    slot.sprite_call = ui::node::SpriteCall::MenuColoured;
                    slot.modulate = MenuGrey(bright, 0x80);
                    AddIconParts(parent, items[entry], 0x13C, y + 6, 0, 0x280, 0x80, values[entry]);
                    y += 0x2E;
                }

                break;
            }
        }

        (void) count;
        ncnt++;

        if (ncnt > 0x3B) {
            ncnt = 0;
        }

        // The message stays the game's window until message windows are on the framework.
        AddMenuDraw(parent, [] {
            MenuTextureReload(AtoraNameMes.tex_block);

            if (AtoraNameMes.mes_made != 0xBB) {
                AtoraNameMes.MakeMesWin(0xBB);
            }

            AtoraNameMes.stay_frame = true;
            AtoraNameMes.edge_alpha = 0x80;
            DrawMenuClsMes(&AtoraNameMes, 0x34, 0x152);
        });
    }
};

// A weapon's sockets, the YES and NO plates and the menus' fill, as they were drawn before their documents, word for word.
struct RetailQuestion {
    static void AddWepHole(ui::node::Control &parent, int x, int y, WEAPON_HAVE *weapon, int selected, int alpha) {
        if (x < 10 || x > 620) {
            return;
        }

        if (weapon == nullptr) {
            return;
        }

        WEAPON_DATA *data = GetWeaponData(weapon->item_no);
        u8           colors[3][3] = {
            {0x80, 0x80, 0x80},
            {0x28, 0x28, 0xA0},
            {0xFF, 0xE8, 0x02},
        };
        x += 10.0f;

        for (int i = 0; i < 6; i++) {
            if (data->hole[i] - 1 < 0) {
                return;
            }

            if (weapon->attach_kind[i] == 3) {
                float width = 26.0f;
                float height = 12.0f;
                AddMenuSprite(parent, WepStatus, CRect_i_(x + 8, y + 16, width, height), CRect_i_(0xD4, 0x134, 0x1A, 0xD)).modulate.a = MenuAlpha(alpha);
            }

            int src_y = 0xE0;
            int filled = 0;

            if (weapon->attach[i].item_no > 0) {
                src_y += 0x2A;
                filled = 1;
            }

            CRect_i_ src(0xD4, src_y, 0x2A, 0x2A);
            AddMenuSpriteColoured(parent, WepStatus, CRect_i_(x + 1, y + 2, 0x2A, 0x29), src, 0, 0, 0, alpha * 80 >> 7);
            u8 *color = nullptr;

            if (data->hole[i] == 2) {
                color = colors[1];

                if (filled) {
                    color = colors[2];
                }
            } else {
                color = colors[0];
            }

            AddMenuSpriteColoured(parent, WepStatus, CRect_i_(x, y + 1, 0x2A, 0x29), src, color[0], color[1], color[2], alpha);
            x += 0x2A;
        }
    }

    static void AddWepAttach(ui::node::Control &parent, int x, int y, WEAPON_HAVE *weapon, int alpha) {
        const int holes = GetWeaponHoleNum(weapon->item_no);

        if (holes <= 0) {
            return;
        }

        for (int i = 0; i < holes; i++) {
            const int item_no = weapon->attach[i].item_no;

            if (item_no >= ITEM_ATTACH_START) {
                const float size = 32.0f;
                int         u = 0;
                int         v = 0;
                CTexture   *texture = RetCTex(item_no, u, v);
                CRect_i_    src(u, v, 32, 32);
                CRect_i_    dest(x, y, size, size);
                AddMenuSprite(parent, texture, dest, src).modulate.a = MenuAlpha(alpha);
                int volume = GetAttachVolumeForMsg(&weapon->attach[i]);

                if (item_no == ITEM_ATTACH_SYNTHESIS_SPHERE) {
                    volume = weapon->attach[i].sphere_weapon_no;
                }

                AddMenuAttachNumber(parent, x, y, 0, 0x280, item_no, volume, alpha);
            }

            x += 42.0f;
        }
    }

    static void DrawDngYesNoDialog(int x, int y, int alpha) {
        CRect_i_ dst(x, y, 0x60, 0x20);
        CRect_i_ src(0, 0, 0x60, 0x20);

        DrawMenuTree([&](ui::node::Control &parent) {
            for (int row = 0; row < 2; row++) {
                AddMenuSprite(parent, BtStatus, dst, src).modulate.a = MenuAlpha(alpha);
                dst.y += 0x1C;
                src.y += 0x20;
            }
        });
    }

    static void AllFillBoxForMenu(unsigned char r, unsigned char g, unsigned char b, unsigned char alpha) {
        DrawMenuTree([&](ui::node::Control &parent) { AddMenuBox(parent, CRect_i_(0, 0, 0x2800, (SCREEN_HEIGHT << 4)), r, g, b, alpha); });
    }
};

// The item board as it was drawn before it was one document, word for word but for its parts' names outside their file and its village pages,
// which aren't an item board's: its marks, its icons one by one, its parts in their order.
struct RetailBoard {
    inline static s8           MenuTrushMark[100];
    inline static CUserStatus *PerBoardStatusPt = nullptr;

    static void AddBoardMark(node::Control &parent, node::GameScreen &screen, int x, int y, int top, int bottom, int alpha) {
        AddGameScreen(parent, screen, [=](node::ScreenValues &values) {
            values.Set("position", node::Vec2{static_cast<float>(x), static_cast<float>(y)});
            values.Set("sheet", node::GamePicture(PerBoardTex));
            values.Set("rows", node::Vec2{static_cast<float>(top), static_cast<float>(bottom)});
            values.Set("alpha", static_cast<double>(MenuAlpha(alpha)));
        });
    }

    static void AddDontSetItemMark(node::Control &parent, int x, int y, int top, int bottom, int alpha) {
        if (y < top - 31 || y > bottom - 1) {
            return;
        }

        static node::GameScreen screen("game:mark_reserved");
        AddBoardMark(parent, screen, x, y, top, bottom, alpha);
    }

    static void AddNowEquipWeaponMark(node::Control &parent, int x, int y, int top, int bottom, int alpha) {
        if (y + 0x28 < top || bottom <= y) {
            return;
        }

        static node::GameScreen screen("game:mark_equipped");
        AddMenuReload(parent, PerBoardTex->block);
        AddBoardMark(parent, screen, x, y, top, bottom, alpha);
    }

    static void SetMenuTrushMark(ITEM_PACK *items) {
        int quick_count = 0;

        for (const auto quantity : items->quick_item_qty) {
            quick_count += quantity;
        }

        for (int slot = items->num - 1; slot >= 0; slot--) {
            if (items->item[slot] < ITEM_DUNGEON_START && quick_count > 0) {
                MenuTrushMark[slot] = 1;
                quick_count--;
            } else {
                MenuTrushMark[slot] = 0;
            }
        }
    }

    static void AddCommonIcons(node::Control &parent, int page, int count, int x, int y, int top, int bottom, int alpha) {
        int       value = 0;
        int       draw_x = 0;
        const int weapon_x = x + 4;
        int       draw_y = y;
        CTexture *icon = nullptr;

        switch (page) {
            case BOARD_PAGE_ATTACH: {
                if (PerBoardPt->menu_kind == PERSONAL_BOARD_WEAPON_ATTACH) {
                    AddMenuReload(parent, MenuShadowReadBlock);
                } else {
                    icon = TexManager.GetTexture("wepicon", -1);

                    if (icon != nullptr) {
                        AddMenuReload(parent, icon->block);
                        WepIcon = icon;
                    }
                }

                draw_x = x + 2;
                const auto *attach = reinterpret_cast<ATTACH_LIST *>(PerBoardPt->consumables);

                for (int i = 0; i < count; i++) {
                    const int id = attach[i].item_no;

                    if (item::AttachmentRoll(id) >= 0) {
                        value = attach[i].status[item::AttachmentRoll(id)];
                    }

                    if (id == ITEM_ATTACH_SYNTHESIS_SPHERE) {
                        value = attach[i].sphere_weapon_no;
                    }

                    AddIconParts(parent, id, draw_x, draw_y, top, bottom, alpha, value);
                    draw_x += 0x28;

                    if (i % 5 == 4) {
                        draw_x = x + 2;
                        draw_y += 0x28;
                    }
                }

                break;
            }
            case BOARD_PAGE_ITEM: {
                draw_x = x;
                const s16 *items = PerBoardPt->item_pack->item;

                for (int i = 0; i < count; i++) {
                    AddIconParts(parent, items[i], draw_x, draw_y, top, bottom, alpha, 0);

                    if (MenuTrushMark[i] != 0) {
                        AddDontSetItemMark(parent, draw_x, draw_y, top, bottom, alpha);
                    }

                    draw_x += 0x28;

                    if (i % 5 == 4) {
                        draw_x = x;
                        draw_y += 0x28;
                    }
                }

                break;
            }
            case BOARD_PAGE_WEAPON: {
                int                chara = 0;
                const WEAPON_HAVE *weapons = PerBoardStatusPt->chara_weapons[0];
                icon = TexManager.GetTexture("wepicon", -1);

                if (icon != nullptr) {
                    AddMenuReload(parent, icon->block);
                    WepIcon = icon;
                }

                draw_x = weapon_x;
                const int party = PerBoardStatusPt->party_size;

                for (int i = 0; i < count; i++) {
                    const int slot = i % 10;
                    const int item_no = weapons[slot].item_no;
                    const int equipped = PerBoardStatusPt->equipped_weapon_slot[i / 10];

                    if (party >= i / 10 + 1 && equipped >= 0 && slot == equipped) {
                        AddNowEquipWeaponMark(parent, draw_x - 2, draw_y - 4, top + 1, bottom, alpha);

                        if (icon != nullptr) {
                            AddMenuReload(parent, icon->block);
                        }
                    }

                    AddIconParts(parent, item_no, draw_x, draw_y, top, bottom, alpha, 0);
                    draw_x += 0x28;

                    if (i % 5 == 4) {
                        draw_x = weapon_x;
                        draw_y += 0x28;

                        if (i != 0 && slot == 9) {
                            chara++;
                            weapons = PerBoardStatusPt->chara_weapons[chara];
                        }
                    }
                }

                break;
            }
            default:
                break;
        }
    }

    static void AddBoardOptions(node::Control &parent, int board_mode, int count, int x, int y, CTexture *texture, int alpha) {
        AddPersonalBoardTag(parent, board_mode, x, y, texture, 0, alpha);
        AddPersonalBoardFrame(parent, x, y, texture, alpha);
        AddPersonalBoardScrollBar(parent, count, x, y, PerBoardPt->scroll, PerBoardPt->top_row, texture, alpha);
        AddPersonalBoardCount(parent, count, x, y, texture, alpha);
    }

    static void DrawPersonalBoard(int x, int y, int board_mode, int alpha, [[maybe_unused]] int unused) {
        const int max = PersonalRetMax(board_mode);
        const int top = y + 9;
        const int bottom = top + 0xA0;
        const int left = x + 0x13;
        const int target_y = y - 0x11 + 0x17 - PerBoardPt->top_row * 40;

        PerBoardPt->y += (target_y - PerBoardPt->y) / 4.0f;
        const int row_y = static_cast<int>(PerBoardPt->y);

        DrawMenuTree([&](node::Control &parent) {
            if (PerBoardPt->menu_kind == PERSONAL_BOARD_ATLA || PerBoardPt->menu_kind == PERSONAL_BOARD_ITEM) {
                AddMenuReload(parent, PerBoardTex->block);
            }

            const int mark = board_mode == BOARD_PAGE_WEAPON ? 2 : 0;
            AddPersonalBoardCells(parent, mark, left, row_y, top, bottom, PerBoardTex, alpha);

            switch (PerBoardPt->menu_kind) {
                case PERSONAL_BOARD_ATLA:
                    AddMenuReload(parent, PerBoardTex->block);
                    break;
                case PERSONAL_BOARD_ITEM:
                    AddMenuReload(parent, ItemMenuWeaponIconReadBlock);
                    break;
                default:
                    break;
            }

            AddCommonIcons(parent, board_mode, max, left + 2, row_y + 6, top, bottom, alpha);
            AddMenuReload(parent, PerBoardTex->block);
            AddBoardOptions(parent, board_mode, max, x, y, PerBoardTex, alpha);
        });
    }
};

// A weapon's pieces in the weapon menu, as they were drawn before their documents, word for word.
struct RetailWeapon {
    inline static RECT WeaponVolumeNumberRect = {212, 500, 12, 13};

    static void AddWepDamage(ui::node::Control &parent, RECT rect, WEAPON_HAVE *weapon, int alpha) {
        int x = rect.x;
        int max_exp = 0;
        int exp = 0;
        int y = rect.y;
        int durability = weapon->durability;
        int now = GetDispVolumeForFloat(weapon->durability_f);
        max_exp = GetWeaponMaxExp(weapon);
        exp = weapon->experience;

        exp = std::min(max_exp, exp);

        exp = std::max(exp, 0);

        if (max_exp <= 0) {
            max_exp = 99;
        }

        int exp_len = exp * 99 / max_exp;
        AddMenuSprite(parent, WepStatus, CRect_i_(rect.x, y, durability, 8), CRect_i_(0x100, 0x70, 8, 8)).modulate.a = MenuAlpha(alpha);
        static int warningcnt = 0;
        warningcnt++;

        if (weapon->durability_f <= 0.1f * weapon->durability || max_exp == exp) {
            abs(static_cast<int>(60.0f * sinf(static_cast<float>(warningcnt) / 18.0f)));
            warningcnt++;

            if (warningcnt > 1000000) {
                warningcnt = 0;
            }
        }

        AddMenuBox(parent, CRect_i_(rect.x * 16, ((y - 1) >> 1) * 16, (durability + 1) * 16, 0x50), 0x4F, 0x4F, 0x4F, alpha);
        GRADATION_COLOR_INFO2 colours{};
        memcpy(&colours, GetGradationColorInfo2(25), sizeof(colours));
        colours.colors[3].a = alpha;
        colours.colors[2].a = alpha;
        colours.colors[1].a = alpha;
        colours.colors[0].a = alpha;
        AddMenuGradation(parent, CRect_i_(rect.x, y, now, 8), colours.colors[0], colours.colors[1], colours.colors[2], colours.colors[3]);
        y += rect.height;
        RECT digits = {0xD4, 0x1F4, 0xC, 0xD};
        x += rect.width;
        AddMenuNumber(parent, durability, x, y, WepStatus, digits, 1, alpha);
        AddMenuSprite(parent, WepStatus, CRect_i_(x - 0x20, y, 0xC, 0xB), CRect_i_(digits.x + 0x78, digits.y, 0xC, 0xC)).modulate.a = MenuAlpha(alpha);
        AddMenuNumber(parent, now, x - 0x20, y, WepStatus, digits, 1, alpha);
        rect.y += 0x14;
        y = rect.y;
        AddMenuSprite(parent, WepStatus, CRect_i_(rect.x, y, exp_len, 8), CRect_i_(0x100, 0x78, 8, 8)).modulate.a = MenuAlpha(alpha);
        int digits_count = GetNumberKeta(max_exp);
        x = rect.x;
        y += rect.height;
        x += digits_count * 0x18;
        AddMenuNumber(parent, max_exp, x, y, WepStatus, digits, 1, alpha);
        x -= digits_count * 0x10;
        AddMenuSprite(parent, WepStatus, CRect_i_(x, y, 0xC, 0xB), CRect_i_(digits.x + 0x78, digits.y, 0xC, 0xC)).modulate.a = MenuAlpha(alpha);
        AddMenuNumber(parent, exp, x, y, WepStatus, digits, 1, alpha);
    }

    static void AddWepStatus(ui::node::Control &parent, int x, int y, WEAPON_HAVE *weapon, int selected, int alpha) {
        int v = 0;

        if (selected != 0) {
            v += 0x34;
        }

        AddMenuSprite(parent, WepStatus, CRect_i_(x, y + 1, 0xAC, 0x33), CRect_i_(0xD4, v, 0xAC, 0x34)).modulate.a = MenuAlpha(alpha);
        RECT rect = {0, 0, 0x30, -7};
        rect.x = x + 0x3E;
        rect.y = y + 0xF;
        AddWepDamage(parent, rect, weapon, alpha);
    }

    static void DrawWepStatus(int x, int y, WEAPON_HAVE *weapon, int selected, int alpha) {
        DrawMenuTree([&](ui::node::Control &parent) { AddWepStatus(parent, x, y, weapon, selected, alpha); });
    }

    static void AddWepVolumeDisplay(ui::node::Control &parent, int x, int y, WEAPON_HAVE *weapon, int alpha) {
        WEAPON_DATA *data = GetWeaponData(weapon->item_no);

        if (data == nullptr) {
            return;
        }

        WEAPON_HAVE total;
        WeaponAllValueSet(weapon, &total, 0);
        CRect_i_ source(0x110, 0xCC, 0x10, 0x10);
        CRect_i_ dest(x, y, source.width, source.height);
        RECT     digits = {0xD4, 0x1F4, 0xC, 0xD};

        if (weapon->best_elem < 5) {
            // The face sheet lives in the main block and WepStatus in the extension block; each is made resident before use.
            AddMenuReload(parent, BtlMenuReadBlock);
            AddMenuSprite(parent, MenuCharaFace, CRect_i_(x, y - 0x10, 0x20, 0x10), CRect_i_(0xE0, weapon->best_elem * 16, 0x20, 0x10)).modulate.a = MenuAlpha(alpha);
            AddMenuReload(parent, BtlMenuExtBlock);
        }

        int values[4] = {0, 0, 0, 0};
        values[0] = total.attack;
        values[1] = total.endurance;
        values[2] = total.speed;
        values[3] = total.magic;
        float rate = GetNowWeaponRate(&total);
        int   limit[4] = {data->attack_max, 99, 99, data->magic_max};
        limit[0] = static_cast<int>(static_cast<float>(limit[0]) * rate);
        limit[3] = static_cast<int>(static_cast<float>(limit[3]) * rate);

        for (int i = 0; i < 4; i++, dest.y += source.height, source.y += source.height) {
            values[i] = std::min(limit[i], values[i]);

            AddMenuSprite(parent, WepStatus, dest, source).modulate.a = MenuAlpha(alpha);
            AddMenuNumber(parent, values[i], dest.x + source.width + digits.width * 3 - 2, dest.y + 2, WepStatus, digits, 1, alpha);
        }
    }

    static void DrawWepVolumeDisplay(int x, int y, WEAPON_HAVE *weapon, int alpha) {
        DrawMenuTree([&](ui::node::Control &parent) { AddWepVolumeDisplay(parent, x, y, weapon, alpha); });
    }

    static void AddWepStatusVolume(ui::node::Control &parent, RECT rect, int width, int *volume, int color, int alpha, int build, int gain) {
        int y = rect.y;
        int fill = static_cast<float>(volume[1] * width) / static_cast<float>(volume[0]);

        fill = std::min(fill, width);

        GRADATION_COLOR_INFO2 gradation{};
        memcpy(&gradation, GetGradationColorInfo2(color), sizeof(gradation));
        gradation.colors[3].a = alpha;
        gradation.colors[2].a = alpha;
        gradation.colors[1].a = alpha;
        gradation.colors[0].a = alpha;
        CRect_i_ bar(rect.x, y, fill, 8);
        AddMenuGradation(parent, bar, gradation.colors[0], gradation.colors[1], gradation.colors[2], gradation.colors[3]);
        fill = static_cast<float>(volume[2] * width) / static_cast<float>(volume[0]);

        fill = std::min(fill, width);

        int number_alpha = 1.5f * alpha;

        if (build == 1 && gain > 0) {
            AddMenuNumberColoured(parent, volume[1], rect.x + rect.width, y + rect.height, WepStatus, WeaponVolumeNumberRect, 2, 0xDC, 0, 0, alpha);
        } else {
            AddMenuNumber(parent, volume[1], rect.x + rect.width, y + rect.height, WepStatus, WeaponVolumeNumberRect, 2, alpha);
        }
    }

    static void AddWeaponStatusWaku(ui::node::Control &parent, int x, int y, int width, int limit) {
        spRGBA colours[2][2] = {
            {{0x3B, 0x68, 0x56, 0x80}, {0x3B, 0x68, 0x56, 0x80}},
            {{0x00, 0x00, 0xE6, 0x80}, {0x00, 0x00, 0xE6, 0x80}}
        };
        CRect_i_ rect(x - 1, y - 1, width + 2, 10);
        AddMenuGradation(parent, rect, colours[limit][0], colours[limit][1], colours[limit][0], colours[limit][1]);
    }

    static void AddLimmitMax(ui::node::Control &parent, int x, int y, int alpha) {
        AddMenuSprite(parent, WepStatus, CRect_i_(x, y, 0x1E, 0xA), CRect_i_(0xF8, 0x158, 0x1E, 0xA)).modulate.a = MenuAlpha(alpha);
    }

    static void AddWeaponStatusTag(ui::node::Control &parent, int x, int y, WEAPON_HAVE *weapon, int build, int weapon_no, int alpha) {
        WEAPON_DATA *built = nullptr;

        if (build == 1) {
            built = GetWeaponData(weapon_no);
        }

        RECT pos = {0, 0, 0x1E, -8};
        pos.x = x + 0x4B;
        pos.y = y + 0x30;
        s16   gauge[2] = {0, 0};
        int   number_x = 0;
        int   bar_y = 0;
        float now = weapon->durability_f;
        gauge[0] = static_cast<int>(now);
        int value = weapon->durability;
        gauge[1] = value;
        number_x = pos.x;
        bar_y = pos.y;
        int shown = static_cast<int>(now);

        if (static_cast<float>(shown) < now) {
            shown = static_cast<int>(1.0f + now);
        }

        int full = value * 0x7E / 99;
        int fill = shown * full / value;

        fill = std::min(fill, 0x7E);

        AddMenuBox(parent, CRect_i_(pos.x * 16, (bar_y >> 1) * 16, full * 16, 0x40), 0x4F, 0x4F, 0x4F, alpha);
        GRADATION_COLOR_INFO2 colours{};
        memcpy(&colours, GetGradationColorInfo2(25), sizeof(colours));
        colours.colors[3].a = alpha;
        colours.colors[2].a = alpha;
        colours.colors[1].a = alpha;
        colours.colors[0].a = alpha;
        AddMenuGradation(parent, CRect_i_(pos.x, bar_y, fill, 8), colours.colors[0], colours.colors[1], colours.colors[2], colours.colors[3]);
        bar_y += pos.height;

        for (int digits = GetNumberKeta(value) - 1; digits > 0; digits--) {
            int width = pos.width;
            number_x += width;
        }

        AddMenuNumber(parent, weapon->durability, number_x, bar_y, WepStatus, WeaponVolumeNumberRect, 1, alpha);
        AddMenuSprite(parent, WepStatus, CRect_i_(number_x - 0x20, bar_y, 0xC, 0xB), CRect_i_(WeaponVolumeNumberRect.x + 0x78, WeaponVolumeNumberRect.y, 0xC, 0xC)).modulate.a = MenuAlpha(alpha);
        AddMenuNumber(parent, shown, number_x - 0x20, bar_y, WepStatus, WeaponVolumeNumberRect, 1, alpha);
        pos.y += 0x18;
        number_x = pos.x;
        bar_y = pos.y;
        int max_exp = GetWeaponMaxExp(weapon);
        int exp_len = (weapon->experience << 7) / max_exp;

        exp_len = std::min(exp_len, 0x7E);

        AddMenuSprite(parent, WepStatus, CRect_i_(pos.x, bar_y, exp_len, 8), CRect_i_(0x100, 0x78, 8, 8)).modulate.a = MenuAlpha(alpha);
        bar_y += pos.height;

        for (int digits = GetNumberKeta(max_exp); digits >= 2; digits--) {
            number_x += WeaponVolumeNumberRect.width * 2;
        }

        int left = AddMenuNumber(parent, max_exp, number_x, bar_y, WepStatus, WeaponVolumeNumberRect, 1, alpha);
        AddMenuSprite(parent, WepStatus, CRect_i_(left - 0xB, bar_y, 0xC, 0xB), CRect_i_(WeaponVolumeNumberRect.x + 0x78, WeaponVolumeNumberRect.y, 0xC, 0xC)).modulate.a = MenuAlpha(alpha);
        AddMenuNumber(parent, weapon->experience, left - 0xB, bar_y, WepStatus, WeaponVolumeNumberRect, 2, alpha);
        int values[4] = {0, 0, 0, 0};
        values[0] = weapon->attack;
        values[1] = weapon->endurance;
        values[2] = weapon->speed;
        values[3] = weapon->magic;
        int bonus[4] = {0, 0, 0, 0};
        int target[4] = {0, 0, 0, 0};

        if (build == 1 && built != nullptr) {
            target[0] = built->attack;
            target[1] = built->endurance;
            target[2] = built->speed;
            target[3] = built->magic;
        }

        WEAPON_DATA *data = GetWeaponData(weapon->item_no);
        int          limit[4] = {data->attack_max, 99, 99, data->magic_max};

        if (build == 0) {
            for (int i = 0; i < 4; i++) {
                bonus[i] = GetWeaponAttachStatusUp(weapon, i + 1);

                bonus[i] = std::max(bonus[i], 0);
            }
        }

        float rate = GetNowWeaponRate(weapon);

        if (build == 1) {
            rate = 1.0f;
        }

        if (!(rate <= 1.0f)) {
            limit[0] = static_cast<int>(static_cast<float>(limit[0]) * rate);
            limit[3] = static_cast<int>(static_cast<float>(limit[3]) * rate);
        }

        RECT row = {0, 0, -4, -2};
        row.x = x + 0x4A;
        row.y = y + 0x60;
        int volume[3] = {0, 0, 0};
        volume[0] = 100;

        for (int i = 0; i < 4; i++) {
            int limited = 0;
            value = values[i];
            volume[1] = value + bonus[i];
            volume[1] = static_cast<int>(static_cast<float>(volume[1]) * rate);

            if (volume[1] >= limit[i]) {
                volume[1] = limit[i];
                limited = 1;
            }

            volume[2] = value;

            volume[2] = std::min(volume[2], limit[i]);

            int length = static_cast<int>(static_cast<float>(volume[1] << 7) / static_cast<float>(volume[0]));

            length = std::min(length, 0x80);

            int diff = target[i] - value;
            AddWeaponStatusWaku(parent, row.x, row.y, length, limited);
            AddWepStatusVolume(parent, row, 0x80, volume, i + 3, alpha, build, diff);

            if (limited != 0) {
                AddLimmitMax(parent, row.x + 4, row.y + 3, 0x80);
            }

            row.y += 0x10;
        }
    }

    static void DrawWeaponStatusTag(int x, int y, WEAPON_HAVE *weapon, int build, int weapon_no, int alpha) {
        DrawMenuTree([&](ui::node::Control &parent) { AddWeaponStatusTag(parent, x, y, weapon, build, weapon_no, alpha); });
    }

    static void AddWeaponElemTag(ui::node::Control &parent, int x, int y, WEAPON_HAVE *weapon, int build, int weapon_no, int alpha) {
        WEAPON_DATA *built = nullptr;

        if (build == 1) {
            built = GetWeaponData(weapon_no);
        }

        int best = weapon->best_elem;

        if (best < 5) {
            int src_y = best * 0x18 + 0x68;
            int tag_y = y + 0x24 + best * 0x18;
            AddMenuSprite(parent, WepStatus, CRect_i_(x + 6, tag_y + 1, 0x2C, 0x18), CRect_i_(0xD4, src_y, 0x2C, 0x18)).modulate.a = MenuAlpha(alpha);
        }

        RECT row = {0, 0, -4, -4};
        row.x = x + 0x4A;
        row.y = y + 0x30;
        float rate = GetNowWeaponRate(weapon);
        int   bonus[5] = {0, 0, 0, 0, 0};
        int   target[5] = {0, 0, 0, 0, 0};

        if (build == 0) {
            for (int i = 0; i < 5; i++) {
                bonus[i] = GetWeaponAttachStatusUp(weapon, i + 8);
            }
        }

        if (build == 1 && built != nullptr) {
            for (int i = 0; i < 5; i++) {
                target[i] = built->elem[i];
            }
        }

        int volume[3] = {0, 0, 0};
        volume[0] = 100;

        for (int i = 0; i < 5; i++) {
            int limited = 0;
            volume[1] = weapon->elem[i] + bonus[i];
            volume[1] = static_cast<int>(static_cast<float>(volume[1]) * rate);

            if (volume[1] >= 99) {
                volume[1] = 99;
                limited = 1;
            }

            volume[2] = weapon->elem[i];

            volume[2] = std::min(volume[2], 99);

            float length = static_cast<float>(volume[1] << 7) / static_cast<float>(volume[0]);
            int   width = static_cast<int>(length);
            AddWeaponStatusWaku(parent, row.x, row.y, static_cast<int>(length), limited);
            int diff = target[i] - weapon->elem[i];
            AddWepStatusVolume(parent, row, 0x80, volume, i + 7, alpha, build, diff);

            if (limited != 0) {
                AddLimmitMax(parent, row.x + 2, row.y + 4, 0x80);
            }

            row.y += 0x18;
        }

        if (best < 5) {
            int mark_y = y + 0x30 + best * 0x18;
            AddMenuSprite(parent, WepStatus, CRect_i_(x + 0x8A, mark_y, 0x42, 0x15), CRect_i_(0xD4, 0x190, 0x42, 0x16)).modulate.a = MenuAlpha((alpha * 0x6E) >> 7);
        }
    }

    static void DrawWeaponElemTag(int x, int y, WEAPON_HAVE *weapon, int build, int weapon_no, int alpha) {
        DrawMenuTree([&](ui::node::Control &parent) { AddWeaponElemTag(parent, x, y, weapon, build, weapon_no, alpha); });
    }

    static void AddWeaponVsMonster(ui::node::Control &parent, int x, int y, WEAPON_HAVE *weapon, int build, int weapon_no, int alpha) {
        WEAPON_DATA *built = nullptr;

        if (build == 1) {
            built = GetWeaponData(weapon_no);
        }

        int  top = y + 0x30;
        RECT row = {0, 0, 0x10, -8};
        row.x = x + 0x22;
        row.y = top;
        int volume[3] = {100, 0, 0};
        int bonus[10] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        int target[10] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

        if (build == 0) {
            for (int i = 0; i < 10; i++) {
                bonus[i] = GetWeaponAttachStatusUp(weapon, i + 14);
            }
        }

        if (build == 1) {
            for (int i = 0; i < 10; i++) {
                target[i] = built->vs_monster[i];
            }
        }

        float rate = GetNowWeaponRate(weapon);

        for (int i = 0; i < 10; i++) {
            int limited = 0;
            volume[1] = weapon->vs_monster[i] + bonus[i];
            volume[1] = static_cast<int>(static_cast<float>(volume[1]) * rate);

            if (volume[1] >= 99) {
                limited = 1;
                volume[1] = 99;
            }

            volume[2] = weapon->vs_monster[i];

            volume[2] = std::min(volume[2], 99);

            float length = static_cast<float>(volume[1] << 6) / static_cast<float>(volume[0]);
            int   width = static_cast<int>(length);
            AddWeaponStatusWaku(parent, row.x, row.y, static_cast<int>(length), limited);
            int diff = target[i] - weapon->vs_monster[i];
            AddWepStatusVolume(parent, row, 0x40, volume, i + 12, alpha, build, diff);

            if (limited != 0) {
                AddLimmitMax(parent, row.x + 0x1E, row.y + 4, 0x80);
            }

            row.y += 0x18;

            if (i == 4) {
                row.x = x + 0x8A;
                row.y = top;
            }
        }
    }

    static void DrawWeaponVsMonster(int x, int y, WEAPON_HAVE *weapon, int build, int weapon_no, int alpha) {
        DrawMenuTree([&](ui::node::Control &parent) { AddWeaponVsMonster(parent, x, y, weapon, build, weapon_no, alpha); });
    }

    static void WeaponOptionStatusDraw(WEAPON_HAVE *weapon, int x, int y, int alpha) {
        int draw_x = x;
        int draw_y = y;
        int flags = weapon->flags;

        for (const ATTACH_LIST &attachment : weapon->attach) {
            int option = attachment.sphere_flags;

            if (option != 0 && option != 1) {
                flags |= option;
            }
        }

        flags = CheckWeaponOptionStatus(flags);
        CTexture *texture = TexManager.GetTexture("charaface", -1);

        if (texture == nullptr) {
            return;
        }

        int      count = 0;
        CRect_i_ source(0xEC, 0x50, 0x14, 0x14);

        DrawMenuTree([&](ui::node::Control &parent) {
            for (int bit = 1; bit <= 13; bit++) {
                if (bit == 8) {
                    source.x -= source.width;
                }

                if (flags & (1 << bit)) {
                    int row = bit;

                    if (bit > 7) {
                        row = bit - 7;
                    }

                    if (bit == 8 && row == 1) {
                        row++;
                    }

                    if (bit == 9 && row == 2) {
                        row--;
                    }

                    source.y = source.height * (row - 1) + 0x50;
                    AddMenuSprite(parent, texture, CRect_i_(draw_x, draw_y, 0x14, 0x15), source).modulate.a = MenuAlpha(alpha);
                    draw_x += source.width;
                    count++;

                    if (count == 5) {
                        draw_x = x;
                        draw_y += source.height;
                    }
                }
            }
        });
    }

    static void WeaponStarDraw(int x, int y, WEAPON_HAVE *weapon, int alpha) {
        if (weapon == nullptr) {
            return;
        }

        CTexture *texture = TexManager.GetTexture("wepstatus", -1);
        int       stars = weapon->synthesis_count;

        if (stars > 49) {
            stars = 49;
        }

        int      draw_x = x + 0x4C;
        CRect_i_ big_star(0x108, 0x176, 0x18, 0x18);

        DrawMenuTree([&](ui::node::Control &parent) {
            for (int i = 0; i < stars / 10; i++, draw_x += big_star.width) {
                AddMenuSprite(parent, texture, CRect_i_(draw_x, y, big_star.width, big_star.height), big_star).modulate.a = MenuAlpha(alpha);
            }

            x -= 6;

            for (int i = 0; i < stars % 10; i++, x += 0x14) {
                AddMenuSprite(parent, texture, CRect_i_(x, y + 0x16, 0x14, 0x14), CRect_i_(0x10A, 0x162, 0x14, 0x14)).modulate.a = MenuAlpha(alpha);
            }
        });
    }

    static void DrawMenuNothing(int x, int y, int width, int height, char *name, int custom, int alpha) {
        CTexture *texture = TexManager.GetTexture(name, -1);
        int       inner_w = width - 0x24;
        int       inner_h = height - 0x24;
        int       u = 0;
        int       v = 0;

        if (custom == 0) {
            u = 0xD4;
            v = 0x159;
        }

        DrawMenuTree([&](ui::node::Control &parent) {
            AddMenuSprite(parent, texture, CRect_i_(x, y, 0x12, 0x12), CRect_i_(u, v, 0x12, 0x12)).modulate.a = MenuAlpha(alpha);
            AddMenuSprite(parent, texture, CRect_i_(x + 0x12, y, inner_w, 0x12), CRect_i_(u + 0x10, v, 4, 0x12)).modulate.a = MenuAlpha(alpha);
            AddMenuSprite(parent, texture, CRect_i_(x + 0x12 + inner_w, y, 0x12, 0x12), CRect_i_(u + 0x12, v, 0x12, 0x12)).modulate.a = MenuAlpha(alpha);
            AddMenuSprite(parent, texture, CRect_i_(x, y + 0x12, 0x12, inner_h), CRect_i_(u, v + 0xE, 0x12, 4)).modulate.a = MenuAlpha(alpha);
            AddMenuSprite(parent, texture, CRect_i_(x + 0x12 + inner_w, y + 0x12, 0x12, inner_h), CRect_i_(u + 0x12, v + 0xE, 0x12, 4)).modulate.a = MenuAlpha(alpha);
            AddMenuSprite(parent, texture, CRect_i_(x, y + 0x12 + inner_h, 0x12, 0x12), CRect_i_(u, v + 0x12, 0x12, 0x12)).modulate.a = MenuAlpha(alpha);
            AddMenuSprite(parent, texture, CRect_i_(x + 0x12, y + 0x12 + inner_h, inner_w, 0x12), CRect_i_(u + 0x10, v + 0x12, 4, 0x12)).modulate.a = MenuAlpha(alpha);
            AddMenuSprite(parent, texture, CRect_i_(x + 0x12 + inner_w, y + 0x12 + inner_h, 0x12, 0x12), CRect_i_(u + 0x12, v + 0x12, 0x12, 0x12)).modulate.a = MenuAlpha(alpha);
            AddMenuSprite(parent, texture, CRect_i_(x - 0x33 + (inner_w >> 1), y - 1 + (inner_h >> 1), 0x86, 0x22), CRect_i_(0xFA, 0x1D2, 0x86, 0x22)).modulate.a = MenuAlpha(alpha);
        });
    }

    static void DrawWeaponTagBoardPort(int x, int y, WEAPON_HAVE *weapon, int build, int weapon_no, int alpha) {
        const int page = WepMenu.tag_page;
        int       tag = 0;
        int       step = 1;
        int       wrapped = 0;

        for (int i = 0; i < 3; i++) {
            int brightness = 128;
            if (page == tag) {
                if (wrapped != 0) {
                    tag = page;
                } else {
                    tag = 2;
                    step = -1;
                    wrapped = 1;
                }
            }
            if (WepMenu.mode == WEP_MENU_ELEMENT && tag != WEP_TAG_ELEMENT) {
                brightness = 64;
            }
            const int top = tag * 0xAA;
            DrawMenuTree([&](ui::node::Control &parent) {
                AddMenuSpriteColoured(parent, WepStatus, CRect_i_(x, y, 0xD4, 0xAA), CRect_i_(0, top, 0xD4, 0xAA), brightness, brightness, brightness, alpha);
            });
            tag += step;
        }

        if (weapon != nullptr) {
            switch (page) {
                case WEP_TAG_STATUS:
                    DrawWeaponStatusTag(x, y, weapon, build, weapon_no, alpha);
                    break;
                case WEP_TAG_ELEMENT:
                    DrawWeaponElemTag(x, y, weapon, build, weapon_no, alpha);
                    break;
                case WEP_TAG_VS_MONSTER:
                    DrawWeaponVsMonster(x, y, weapon, build, weapon_no, alpha);
                    break;
                default:
                    break;
            }
        }
    }
};

// The Allies page's gauges and panel as they were drawn before their documents, word for word; the badge where it stands before it bobs.
struct RetailAllies : RetailMemberPanel {
    static void AddOtherCharaStatus(ui::node::Control &parent, int x, int y, int chara, int alpha) {
        int bar_x = x - 5;
        int bar_y = y + 3;

        if (bar_y > 0xDC) {
            bar_y--;
        }

        CDngStatusData *status = BtlMenuStatusPt;
        float           hp = status->hp[chara];
        float           max_hp = status->max_hp[chara];

        max_hp = std::max(max_hp, 1.0f);

        int          slot = status->equipped_weapon_slot[chara];
        WEAPON_HAVE *weapons = status->chara_weapons[chara];
        WEAPON_HAVE *weapon = &weapons[slot];

        if (weapon == nullptr) {
            return;
        }

        float whp = weapon->durability_f;
        float max_whp = weapon->durability;

        max_whp = std::max(max_whp, 1.0f);

        int   water = static_cast<int>(status->water_now[chara]);
        int   max_water = static_cast<int>(status->water_max[chara]);
        float values[4] = {hp, max_hp, whp, max_whp};
        AddMenuBox(parent, CRect_i_((bar_x - 3) * 16, ((bar_y - 2) >> 1) * 16, 0x3A0, 0x30), 0x14, 0x14, 0x14, alpha);
        int hp_len = static_cast<int>(52.0f * hp / max_hp);
        AddMenuBox(parent, CRect_i_(bar_x * 16, (bar_y >> 1) * 16, 0x340, 0x20), 0x4F, 0x4F, 0x4F, alpha);
        CRect_i_ hp_rect(bar_x * 16, (bar_y >> 1) * 16, hp_len * 16, 0x20);
        int      r = 0x4D;
        int      g = 0xE7;
        int      b = 0xA5;

        if (!(15.6f < hp_len)) {
            r = 0xD6;
            g = 0x76;
            b = 0xEA;
        }

        AddMenuBox(parent, hp_rect, r, g, b, alpha);
        AddMenuBox(parent, CRect_i_((bar_x + 1) * 16, ((bar_y + 4) >> 1) * 16, 0x3A0, 0x30), 0x14, 0x14, 0x14, alpha);
        float whp_len = 52.0f * whp / max_whp;
        int   whp_width = static_cast<int>(whp_len);
        AddMenuBox(parent, CRect_i_((bar_x + 4) * 16, ((bar_y + 6) >> 1) * 16, 0x340, 0x20), 0x4F, 0x4F, 0x4F, alpha);
        AddMenuBox(parent, CRect_i_((bar_x + 4) * 16, ((bar_y + 6) >> 1) * 16, static_cast<int>(whp_len) * 16, 0x20), 0xFF, 0xB1, 0x49, alpha);
        AddMenuBox(parent, CRect_i_((bar_x + 5) * 16, ((bar_y + 10) >> 1) * 16, 0x3A0, 0x40), 0x14, 0x14, 0x14, alpha);
        int water_len = water * 0x34 / max_water;
        AddMenuBox(parent, CRect_i_((bar_x + 8) * 16, ((bar_y + 12) >> 1) * 16, 0x340, 0x20), 0x4F, 0x4F, 0x4F, alpha);
        AddMenuBox(parent, CRect_i_((bar_x + 8) * 16, ((bar_y + 12) >> 1) * 16, water_len * 16, 0x20), 0xC8, 0xEF, 0xF2, alpha);
    }

    static void AddDngComStatus(ui::node::Control &parent, int x, int y, int chara, int alpha) {
        CTexture *texture = TexManager.GetTexture("charastb", -1);
        int       left = x - 6;
        int       fill = 0;
        int       row_y = 0;
        float     unused_scale[2] = {0.0f, 0.0f};
        float     hp = BtlMenuStatusPt->hp[chara];
        float     max_hp = BtlMenuStatusPt->max_hp[chara];

        if (max_hp < 1.0f) {
            max_hp = 32.0f;
        }

        int          slot = BtlMenuStatusPt->equipped_weapon_slot[chara];
        WEAPON_HAVE *weapons = BtlMenuStatusPt->chara_weapons[chara];
        WEAPON_HAVE *weapon = &weapons[slot];

        if (weapon == nullptr) {
            return;
        }

        float whp = weapon->durability_f;
        float max_whp = weapon->durability;

        if (max_whp < 1.0f) {
            max_whp = 32.0f;
        }

        float values[2][2] = {
            {hp,  max_hp },
            {whp, max_whp}
        };
        float full[2] = {200.0f, 99.0f};
        int   unused_colour[6] = {64, 212, 162, 255, 128, 0};
        int   colour_no[2] = {22, 25};
        row_y = 0x50;

        if (y % 2 == 0) {
            y--;
        }

        for (int i = 0; i < 2; i++) {
            int length = static_cast<int>(148.0f * values[i][1] / full[i]);
            AddMenuSprite(parent, texture, CRect_i_(left + 0x10, y + 5, 4, 0xF), CRect_i_(0x10, 0xB0, 4, 0x10)).modulate.a = MenuAlpha(alpha);
            AddMenuSprite(parent, texture, CRect_i_(left + 0x14, y + 5, length, 0xF), CRect_i_(0x14, 0xB0, 4, 0x10)).modulate.a = MenuAlpha(alpha);
            AddMenuSprite(parent, texture, CRect_i_(left + 0x13 + length, y + 5, 4, 0xF), CRect_i_(0x18, 0xB0, 4, 0x10)).modulate.a = MenuAlpha(alpha);
            fill = static_cast<int>(static_cast<float>(length) * values[i][0] / values[i][1]);

            if (i == 0) {
                if (hp < 0.3f * max_hp) {
                    colour_no[i]++;
                }

                if (hp < 0.15f * max_hp) {
                    colour_no[i]++;
                }
            }

            GRADATION_COLOR_INFO2 colours{};
            memcpy(&colours, GetGradationColorInfo2(colour_no[i]), sizeof(colours));
            colours.colors[3].a = alpha;
            colours.colors[2].a = alpha;
            colours.colors[1].a = alpha;
            colours.colors[0].a = alpha;
            AddMenuGradation(parent, CRect_i_(left + 0x14, y + 6, fill, 6), colours.colors[0], colours.colors[1], colours.colors[2], colours.colors[3]);
            int number_x = left + 0x4C + length;

            while (x + 0x9A < number_x) {
                number_x--;
            }

            int numbers[2];
            numbers[0] = GetDispVolumeForFloat(values[i][0]);
            numbers[1] = GetDispVolumeForFloat(values[i][1]);
            AddStatusNumberNowAndMax(parent, numbers[0], numbers[1], number_x, y + 6, alpha);
            y += 0x10;
            row_y += 0x10;
        }

        int drops = static_cast<int>(BtlMenuStatusPt->water_max[chara]) / 10;
        int drop_x = left + 0x12;

        for (int i = 0; i < drops - 1; i++) {
            AddMenuSprite(parent, texture, CRect_i_(drop_x, y + 5, 0x12, 0x13), CRect_i_(0x22, 0x9C, 0x12, 0x14)).modulate.a = MenuAlpha(alpha);
            drop_x += 0x12;
        }

        AddMenuSprite(parent, texture, CRect_i_(drop_x, y + 5, 0x18, 0x14), CRect_i_(0x34, 0x9C, 0x18, 0x14)).modulate.a = MenuAlpha(alpha);
        int water_alpha = (alpha * 0x50) >> 7;
        int full_drops = static_cast<int>(BtlMenuStatusPt->water_now[chara]) / 10;

        for (int i = 0; i < full_drops; i++) {
            AddMenuSprite(parent, texture, CRect_i_(left + 0x13 + i * 0x12, y, 0x10, 0x14), CRect_i_(0, 0x88, 0x10, 0x14)).modulate.a = MenuAlpha(water_alpha);
        }

        int rest = static_cast<int>(BtlMenuStatusPt->water_now[chara]) % 10;

        if (rest != 0) {
            AddMenuSprite(parent, texture, CRect_i_(left + 0x13 + full_drops * 0x12, y, 0x10, 0x14), CRect_i_((3 - static_cast<int>(static_cast<float>(rest) / 2.5f)) * 16, 0x88, 0x10, 0x14)).modulate.a = MenuAlpha(water_alpha);
        }
    }

    static void AddSelCharaStatus(ui::node::Control &parent, float x, float y, int chara, int alpha) {
        int       u = 0;
        int       v = 0;
        int       px = static_cast<int>(x - 144.0f);
        float     top = 1.0f + y;
        int       py = static_cast<int>(top - 24.0f);
        CTexture *texture = TexManager.GetTexture("charastb", -1);

        AddMenuSprite(parent, texture, CRect_i_(px, py - 1, 0x100, 0x88), CRect_i_(0, 0, 0x100, 0x88)).modulate.a = MenuAlpha(alpha);
        RECT digits = {0x40, 0x88, 0xC, 0xE};
        AddMenuNumber(parent, static_cast<int>(BtlMenuStatusPt->defense[chara]), px + 0x5E, py + 0x72, texture, digits, 1, alpha);

        px = static_cast<int>(x - 132.0f);
        py = static_cast<int>(10.0f + y);
        AddDngComStatus(parent, px, py, chara, alpha);
        px = static_cast<int>(x - 110.0f);
        py = static_cast<int>(top - 18.0f);
        // The member's name, each letter over its shadow, placed as the save board places a name 0xE further right.
        if (const s16 *name = static_cast<short *>(BtlMenuSaveDataPt->GetCharaName(chara)); name != nullptr) {
            const std::array<CTexture *, 4> fonts = {BtlAlpha, BtlKata, BtlHira, BtlEuro};
            for (const SaveBoardNameCell &cell : SaveBoardNameCells(px + 0x44 - 0x36, py, name)) {
                CTexture *font = fonts[static_cast<std::size_t>(cell.sheet)];
                if (font == nullptr) {
                    continue;
                }
                const CRect_i_ cell_rect(cell.cell_x, cell.cell_y, 0x16, 0x17);
                AddMenuSprite(parent, font, CRect_i_(cell.x + 2, cell.y + 2, 0x16, 0x15), cell_rect).modulate = MenuGrey(10, alpha);
                AddMenuSprite(parent, font, CRect_i_(cell.x, cell.y, 0x16, 0x15), cell_rect).modulate.a = MenuAlpha(alpha);
            }
        }
        px = static_cast<int>(x - 118.0f - 12.0f);
        py = static_cast<int>(70.0f + y);
        int          slot = BtlMenuStatusPt->equipped_weapon_slot[chara];
        WEAPON_HAVE *row = BtlMenuStatusPt->chara_weapons[chara];
        WEAPON_HAVE *weapon = &row[slot];

        if (weapon != nullptr) {
            CTexture *icon = RetCTex(weapon->item_no, u, v);

            if (icon != nullptr) {
                WEAPON_HAVE total;
                WeaponAllValueSet(weapon, &total, 0);
                AddMenuSprite(parent, icon, CRect_i_(px + 2, py + 2, 0x20, 0x20), CRect_i_(u, v, 0x20, 0x20)).modulate.a = MenuAlpha(alpha);
                AddMenuNumber(parent, total.attack, px + 0x20, py + 0x14, texture, digits, 1, alpha);
            }
        }

        px = static_cast<int>(x - 34.0f);
        py = static_cast<int>(64.0f + y);
        px = static_cast<int>(x - 40.0f);
        AddCharaStatusMsg(parent, px, static_cast<int>(68.0f + y), chara, 1, alpha);
    }
};

// The Georama parts' page's pieces as they were drawn before their documents, word for word, with counters of their own for their bobs.
struct RetailGeorama {
    inline static int       AtoraHeyCnt = 0;
    inline static int       CompMsgCt = 0;
    inline static CTexture *Sozai = nullptr;
    inline static CTexture *HoleGray = nullptr;
    inline static CTexture *HoleGold = nullptr;
    inline static CTexture *CompleteTex = nullptr;

    // A gauge with nothing empty was a picture no rows tall; nothing here.
    static ui::node::TextureRect &AddMenuSprite(ui::node::Control &parent, const CTexture *texture, const CRect_i_ &dest, const CRect_i_ &source) {
        static ui::node::Control nowhere;
        return game::AddMenuSprite(dest.height == 0 ? nowhere : parent, texture, dest, source);
    }

    static CTexture *RetCTexAtora(int tip_no, int &x, int &y) {
        int tex_no = GetEditAtraChipData(MenuAtoraSel.map_no, tip_no)->tex_no;
        x = ((tex_no + 7) % 7) * 36;
        y = (tex_no / 7) * 36;
        return tip_no < 40 ? ObTip : ObPerson;
    }

    static void AddAtoraParts(ui::node::Control &parent, int x, int y, int tip_no, int top, int bottom, int alpha) {
        int src_x = 0;
        int src_y = 0;

        if (x < 340 || x > 600) {
            return;
        }

        if (y < 80 || y > 300) {
            return;
        }

        if (y < top - 35 || bottom <= y) {
            return;
        }

        if (tip_no < 0) {
            return;
        }

        CTexture *texture = RetCTexAtora(tip_no, src_x, src_y);

        if (texture == nullptr) {
            return;
        }

        int height = 36;
        MenuTextureClip(y, src_y, height, top, bottom);
        CRect_i_ src(src_x, src_y, 36, height);
        CRect_i_ shadow(x + 2, y + 1, 36, height);
        AddMenuSpriteColoured(parent, texture, shadow, src, 0, 0, 0, (alpha * 80) >> 7);
        CRect_i_ dest(x, y, 36, height);
        AddMenuSprite(parent, texture, dest, src).modulate.a = MenuAlpha(alpha);
    }

    static int AtoraAllTipGet(int parts_no) {
        EDITPARTS_INFO *info = CommonMenuAtoraInfo->GetPartsInfo(parts_no);

        if (info == nullptr) {
            return 0;
        }

        int result = 1;

        for (const EDITPARTS_ELEMENT &element : info->elements) {
            if (0 <= element.id && element.enabled == 0) {
                result = 0;
                break;
            }
        }

        return result;
    }

    static int AlreadyPeopleTalk(int map_no, int chip_no) {
        SV_GRD_NPC *npc = SaveData->GetGrdNPCData(map_no, chip_no - 40);

        if (npc == nullptr || chip_no - 40 < 0) {
            return 1;
        }

        return npc->talk_message;
    }

    static int AtoraCompOrEvent(EDITPARTS_INFO *info) {
        EDIT_PARTS_ATRA *atra = GetEditAtraPartsData(MenuAtoraSel.map_no, info->parts_no);

        if (atra == nullptr) {
            return 0;
        }

        if (atra->kind == 0) {
            return 0;
        }

        int complete = CommonMenuAtoraInfo->CheckComplete(info->parts_no);
        int filled = 0;
        int talked = 1;
        int done = 0;

        if (info != nullptr) {
            if (info->placed == info->stock) {
                filled = 1;
            }

            for (const EDITPARTS_ELEMENT &element : info->elements) {
                if (element.id >= 40 && element.npc_no >= 0 && AlreadyPeopleTalk(MenuAtoraSel.map_no, element.id) == 0) {
                    talked = 0;
                }
            }

            if (info->completion_flags & 1) {
                done = 1;
            }
        }

        int result = 0;

        if (complete && filled && talked && !done) {
            result = 1;
        }

        return result;
    }

    static int AtoraTipStatusSearch(EDITPARTS_INFO *info, int slot) {
        if (info == nullptr) {
            return ATORA_LINK_NONE;
        }

        if (info->elements[slot].id < 0) {
            return -1;
        }

        int link = info->elements[slot].required_element;

        if (link < 0 || info->elements[slot].enabled != 0) {
            return ATORA_LINK_NONE;
        }

        int code = (link < 3 && slot >= 3) ? ATORA_LINK_ABOVE : ATORA_LINK_BESIDE;

        if (info->elements[link].enabled == 0) {
            code += 10;
        }

        int next = info->elements[link].required_element;

        if (next >= 0 && info->elements[next].enabled == 0) {
            code += 10;
        }

        return code;
    }

    static int AtraTipCanDisplay(EDIT_CHIP_ATTACH_DATA *attach) {
        int display = 1;

        if (attach != nullptr && attach->id < 40 && attach->npc_no >= 0 && (SaveData->GetGrdNPCData(MenuAtoraSel.map_no, attach->npc_no)->flags & 2) == 0) {
            display = 0;
        }

        return display;
    }

    static void AddAtoraTipRelation(ui::node::Control &parent, int x, int y, EDITPARTS_INFO *info, int slot, int link, int alpha) {
        int dx = 0;
        int dy = 0;
        int u = 0;
        int v = 0;
        int height = 0;

        if (info != nullptr) {
            static int tipcurCnt = 0;

            u = 172;
            v = 390;
            height = 14;

            // Only link codes ending in 1 or 2 give the arrow an offset.
            if (link > 0) {
                switch (link % 10) {
                    case ATORA_LINK_BESIDE:
                        dx = -10;
                        dy = 8;
                        u += 12;
                        break;
                    case ATORA_LINK_ABOVE:
                        dx = 12;
                        dy = -12;
                        break;
                }
            }

            if (tipcurCnt % 460 > 200) {
                dy += 3;
                v += 14;
                height = 10;
            }

            if (link < 49 && link >= 20) {
                return;
            }

            if (link < 50 && link > 0) {
                AddMenuSprite(parent, Sozai, CRect_i_(x + dx, y + dy, 12, height), CRect_i_(u, v, 12, height)).modulate.a = MenuAlpha(alpha);
            }

            if (link >= 10) {
                AddMenuSprite(parent, Sozai, CRect_i_(x, y, 36, 35), CRect_i_(220, 346, 36, 37)).modulate.a = MenuAlpha(alpha);
            }

            tipcurCnt++;

            if (tipcurCnt < 0 || tipcurCnt > 999999) {
                tipcurCnt = 0;
            }
        }
    }

    static void AtoraTipGetTexPos(int tip_no, int &x, int &y) {
        int tex_no = GetEditAtraChipData(MenuAtoraSel.map_no, tip_no)->tex_no;

        if (tip_no >= 40) {
            x = 144;
            y = 180;
        } else if (0 <= tex_no && tex_no < 40) {
            x = (tex_no % 7) * 36;
            y = (tex_no / 7) * 36;
        }
    }

    static void AddAtoraTipObjectOrPerson(ui::node::Control &parent, int x, int y, int tip_no, int dark, int alpha) {
        int       u = 0;
        int       v = 0;
        CTexture *texture = RetCTexAtora(tip_no, u, v);
        CRect_i_  source(u, v, 0x24, 0x24);
        int       red = 0x80;
        int       green = 0x80;
        int       blue = 0x80;

        if (dark != 0) {
            red = 0x80;
            green = 0x44;
            blue = 0;
        }

        AddMenuSpriteColoured(parent, texture, CRect_i_(x, y, source.width, source.height - 1), source, red, green, blue, alpha);
    }

    static CTexture *AtoraTipHoleTexInfoGet(int gold, unsigned char *color) {
        if (gold) {
            color[0] = 0x8C;
            color[1] = 0x80;
            color[2] = 0x50;
            return HoleGold;
        }

        color[0] = 0x80;
        color[1] = 0x80;
        color[2] = 0x80;
        return HoleGray;
    }

    static void AddAtraBuildNum(ui::node::Control &parent, EDITPARTS_INFO *info, int x, int y, int alpha) {
        RECT digit = {0, 212, 12, 12};

        int num_x = x + 8;

        if ((info->stock - info->placed) / 10 > 0) {
            num_x += 24;
        } else {
            num_x += 12;
        }

        if (info->stock / 10 > 0) {
            num_x += 24;
        } else {
            num_x += 12;
        }

        num_x = AddMenuNumber(parent, info->stock, num_x, y + 5, StayTex, digit, 1, alpha);
        AddMenuSprite(parent, StayTex, CRect_i_(num_x - 10, y + 5, 12, 12), CRect_i_(120, digit.y, 12, 12)).modulate.a = MenuAlpha(alpha);
        AddMenuNumber(parent, info->stock - info->placed, num_x - 7, y + 5, StayTex, digit, 1, alpha);
    }

    static void AddAtoraPlateHaichiBar(ui::node::Control &parent, EDITPARTS_INFO *info, int x, int y, int flag) {
        int      empty = 83 - info->placed * 83 / info->stock;
        CRect_i_ src(244, 323 - empty, 12, empty);
        CRect_i_ dest(x + 12, y + 107 - empty, 12, empty);
        AddMenuSprite(parent, Sozai, dest, src).modulate.a = MenuAlpha(flag);
        AddAtraBuildNum(parent, info, x, y, flag);
    }

    static void AddAtora(ui::node::Control &parent, int x, int y, int parts_index, int alpha) {
        std::array<unsigned char, 4> colour{};

        if (y < -100 || y > 0x1CC) {
            return;
        }

        EDITPARTS_INFO *info = CommonMenuAtoraInfo->GetPartsInfo(parts_index);

        if (info == nullptr) {
            return;
        }

        EDIT_PARTS_ATRA *parts = GetEditAtraPartsData(MenuAtoraSel.map_no, info->parts_no);
        int              complete = CommonMenuAtoraInfo->CheckComplete(parts_index);
        int              all_tips = AtoraAllTipGet(parts_index);
        int              event = AtoraCompOrEvent(info);
        int              u = 0;
        int              v = 0;

        if (all_tips != 0 || (info->obtained != 0 && info->elements[0].id < 0)) {
            v = 0x78;
        }

        AddMenuSprite(parent, Sozai, CRect_i_(x, y, 0x100, 0x78), CRect_i_(0, v, 0x100, 0x79)).modulate.a = MenuAlpha(alpha);

        if (0 < info->stock && MenuAtoraSel.map_no != 5) {
            AddAtoraPlateHaichiBar(parent, info, x, y, alpha);
        }

        int picture_x = x + 0x20;
        int picture_y = y + 8;
        int draw_picture = 1;
        int tex_no = parts->tex_no;
        u = (tex_no / 6) * 0x54 + 0x104;
        v = (tex_no + 6) % 6 * 0x54;

        if (MenuAtoraSel.map_no == 5) {
            if (complete == 0) {
                draw_picture = 0;
            } else {
                picture_x = x + 0x14;
                picture_y = y + 0xC;
            }
        }

        if (draw_picture != 0) {
            AddMenuSprite(parent, Sozai, CRect_i_(picture_x, picture_y, 0x54, 0x54), CRect_i_(u, v, 0x54, 0x54)).modulate.a = MenuAlpha(alpha);
        }

        u = 0;
        v = 0;
        int slot_x = 0x78;
        int slot_y = 8;

        if (parts->elements[0].id < 0) {
            AddMenuSprite(parent, Sozai, CRect_i_(x + 0x88, y - 1, 0x78, 0x5D), CRect_i_(0, 0xF0, 0x78, 0x5C)).modulate.a = MenuAlpha(alpha);
            AddMenuSprite(parent, Sozai, CRect_i_(x + 0x88, y + 7, 0x64, 0x1C), CRect_i_(0, 0x164, 0x64, 0x1C)).modulate.a = MenuAlpha(alpha);
        } else if (event == 0) {
            for (int i = 0; i < 6; i++) {
                GetEditAtraChipData(MenuAtoraSel.map_no, parts->elements[i].id);
                EDIT_CHIP_ATTACH_DATA *chip = &parts->elements[i];

                if (chip->id >= 0) {
                    int status = AtoraTipStatusSearch(info, i);

                    if (AtraTipCanDisplay(chip) == 0) {
                        status = ATORA_LINK_HIDDEN;
                    }

                    int tip_x = x + slot_x;
                    int tip_y = y + slot_y;
                    AddAtoraTipRelation(parent, tip_x, tip_y, info, i, status, alpha);

                    if ((chip->required_element < 0 || status < 3) && status != ATORA_LINK_HIDDEN) {
                        AtoraTipGetTexPos(chip->id, u, v);
                        CTexture *hole = AtoraTipHoleTexInfoGet(all_tips, colour.data());
                        AddMenuSpriteColoured(parent, hole, CRect_i_(tip_x, tip_y, 0x24, 0x24), CRect_i_(u, v, 0x24, 0x25), colour[0], colour[1], colour[2], alpha);
                    }

                    if (info->elements[i].enabled != 0) {
                        AddAtoraTipObjectOrPerson(parent, tip_x, tip_y, info->elements[i].id, all_tips, alpha);

                        if (complete == 0 && chip->npc_no >= 0 && AlreadyPeopleTalk(MenuAtoraSel.map_no, chip->id) == 0 && AtoraHeyCnt % (chip->id + 0x4B) < 0x46) {
                            AddMenuSprite(parent, CompleteTex, CRect_i_(tip_x - 9, tip_y - 7, 0x20, 0x15), CRect_i_(0xE2, 0, 0x20, 0x16)).modulate.a = MenuAlpha(alpha);
                        }
                    }
                }

                slot_x += 0x2C;

                if (i == 2) {
                    slot_x = 0x78;
                    slot_y = 0x35;
                }
            }
        } else {
            int base_x = x + 0x70;
            int base_y = y + 6;
            int count = 0;

            for (const EDITPARTS_ELEMENT &element : info->elements) {
                if (element.id < 0) {
                    break;
                }

                count++;
            }

            float wave = cosf(PI * CompMsgCt / (160.0f + (count >> 1)));
            base_x = static_cast<int>(static_cast<float>(base_x - 6) + 6.0f * wave);
            base_y = static_cast<int>(static_cast<float>(base_y) + 2.0f * wave);
            float width = 128.0f + 6.0f * wave;
            float height = 88.0f + 3.0f * wave;
            base_x = static_cast<int>(static_cast<float>(base_x) + 8.0f * cosf(PI * CompMsgCt / (180.0f + count)));
            base_y = static_cast<int>(static_cast<float>(base_y) + 4.0f * sinf(PI * CompMsgCt / (140.0f + count)));
            AddMenuSprite(parent, CompleteTex, CRect_i_(base_x, base_y, static_cast<int>(width), static_cast<int>(height)), CRect_i_(0, 0x28, 0x80, 0x58)).modulate.a = MenuAlpha(alpha);
        }

        CompMsgCt++;

        if (CompMsgCt >= 320000 || CompMsgCt < 0) {
            CompMsgCt = 0;
        }
    }

    static void AddAtoraNothing(ui::node::Control &parent, int x, int y, int alpha) {
        AddMenuSprite(parent, Sozai, CRect_i_(x, y, 18, 18), CRect_i_(184, 346, 18, 18)).modulate.a = MenuAlpha(alpha);
        AddMenuSprite(parent, Sozai, CRect_i_(x + 18, y, 220, 18), CRect_i_(200, 346, 4, 18)).modulate.a = MenuAlpha(alpha);
        AddMenuSprite(parent, Sozai, CRect_i_(x + 238, y, 18, 18), CRect_i_(202, 346, 18, 18)).modulate.a = MenuAlpha(alpha);
        AddMenuSprite(parent, Sozai, CRect_i_(x, y + 18, 18, 84), CRect_i_(184, 360, 18, 4)).modulate.a = MenuAlpha(alpha);
        AddMenuSprite(parent, Sozai, CRect_i_(x + 238, y + 18, 18, 84), CRect_i_(202, 360, 18, 4)).modulate.a = MenuAlpha(alpha);
        AddMenuSprite(parent, Sozai, CRect_i_(x, y + 102, 18, 18), CRect_i_(184, 364, 18, 18)).modulate.a = MenuAlpha(alpha);
        AddMenuSprite(parent, Sozai, CRect_i_(x + 18, y + 102, 220, 18), CRect_i_(200, 364, 4, 18)).modulate.a = MenuAlpha(alpha);
        AddMenuSprite(parent, Sozai, CRect_i_(x + 238, y + 102, 18, 18), CRect_i_(202, 364, 18, 18)).modulate.a = MenuAlpha(alpha);
        int lang = GetMenuLangFlag();
        // Horizontal offset of the message, by menu language.
        constexpr std::array<s8, 7> message_x = {64, 64, 64, 64, 54, 64, 64};
        AddMenuSprite(parent, Sozai, CRect_i_(x + message_x[lang], y + 44, 132, 30), CRect_i_(124, 418, 132, 30)).modulate.a = MenuAlpha(alpha);
    }

    static void FadeEffect(CTexture *frame) {
        DrawMenuTree([&](ui::node::Control &parent) {
            spRGBA top;
            spRGBA bottom;
            bottom.r = bottom.g = bottom.b = 0x40;
            top.r = top.g = top.b = 0x40;
            bottom.a = 0x80;
            top.a = 0x80;
            AddMenuSprite(parent, frame, CRect_i_(0, 0, 320, 1), CRect_i_(0, 0, 320, 1)).shade = ui::node::Corners{MenuColour(top), MenuColour(top), MenuColour(bottom), MenuColour(bottom)};
            AddMenuSprite(parent, frame, CRect_i_(0, 1, 320, 60), CRect_i_(0, 0, 320, 61)).shade = ui::node::Corners{MenuColour(top), MenuColour(top), MenuColour(bottom), MenuColour(bottom)};
            top.a = 0x80;
            bottom.a = 0;
            AddMenuSprite(parent, frame, CRect_i_(0, 61, 320, 59), CRect_i_(0, 60, 320, 60)).shade = ui::node::Corners{MenuColour(top), MenuColour(top), MenuColour(bottom), MenuColour(bottom)};
            top.a = 0;
            bottom.a = 0x80;
            AddMenuSprite(parent, frame, CRect_i_(0, 277, 320, 89), CRect_i_(0, 276, 320, 90)).shade = ui::node::Corners{MenuColour(top), MenuColour(top), MenuColour(bottom), MenuColour(bottom)};
            bottom.a = 0x80;
            top.a = 0x80;
            AddMenuSprite(parent, frame, CRect_i_(0, 366, 320, 1), CRect_i_(0, 366, 320, 1)).shade = ui::node::Corners{MenuColour(top), MenuColour(top), MenuColour(bottom), MenuColour(bottom)};
            AddMenuSprite(parent, frame, CRect_i_(0, 367, 320, 113), CRect_i_(0, 366, 320, 114)).shade = ui::node::Corners{MenuColour(top), MenuColour(top), MenuColour(bottom), MenuColour(bottom)};
        });
    }
};

// The shops' tickets, their balance and a list's icons as they were drawn before their documents, word for word, what the deal comes to given here.
struct RetailShop {
    inline static CTexture *ShopBoard = nullptr;
    inline static int       bought = 0;
    inline static int       sold = 0;
    static int              BuyMoneyCheck2() { return bought; }
    static int              SellMoneyCheck2() { return sold; }

    static void AddShopIcons(ui::node::Control &parent, short *item_no, unsigned char *value, int count, int x, int y, int clip_top, int clip_bottom, int alpha) {
        int draw_x = x;
        int draw_y = y;

        for (int i = 0; i < count; i++) {
            AddIconParts(parent, item_no[i], draw_x, draw_y, clip_top, clip_bottom, alpha, value[i]);
            draw_x += 0x28;

            if (i % 5 == 4) {
                draw_x = x;
                draw_y += 0x28;
            }
        }
    }

    static void AddSmallSellTicket(ui::node::Control &parent, int selected, int x, int y, int clip_top, int clip_bottom, int alpha) {
        int draw_x = x + 0x16;
        int draw_y = y + 0x18;
        int v = 0xB0;
        int height = 0xC;

        if (selected) {
            v = 0xBC;
        }

        if (!(clip_top < draw_y + 0xC && clip_bottom > draw_y)) {
            return;
        }

        MenuTextureClip(draw_y, v, height, clip_top, clip_bottom);
        AddMenuSprite(parent, ShopBoard, CRect_i_(draw_x, draw_y, 0x10, height), CRect_i_(0x130, v, 0x10, height)).modulate.a = MenuAlpha(alpha);
    }

    static void AddBigSellTicket(ui::node::Control &parent, int selected, int money, int x, int y, int alpha) {
        int  draw_x = x + 0x12;
        int  draw_y = y + 0x14;
        int  u = 0x1A0;
        RECT clip = {0x140, 0xB0, 8, 0xC};

        if (selected) {
            u = 0x1CC;
            clip.y += 0xC;
        }

        AddMenuSprite(parent, ShopBoard, CRect_i_(draw_x, draw_y, 0x2C, 0x20), CRect_i_(u, 0xB0, 0x2C, 0x20)).modulate.a = MenuAlpha(alpha);
        AddMenuNumber(parent, money, draw_x + 0x24, draw_y + 0xE, ShopBoard, clip, 0, alpha);
    }

    static void AddMoneyCheckBoard2(ui::node::Control &parent, int x, int y, int alpha) {
        AddMenuSprite(parent, ShopBoard, CRect_i_(x, y + 1, 0x60, 0x1B), CRect_i_(0xD0, 0xC0, 0x60, 0x1C)).modulate.a = MenuAlpha(alpha);
        int  buy = BuyMoneyCheck2();
        int  balance = SellMoneyCheck2() - buy;
        RECT digits = {0, 0xDC, 0xC, 0xC};
        int  u;
        int  v;

        if (balance < 0) {
            digits.y += 0xC;
            u = 0x84;
            v = 0xE8;
        }

        if (balance > 0) {
            digits.y += 0x18;
            u = 0x78;
            v = 0xF4;
        }

        x += 0x54;
        y += 7;
        x = AddMenuNumber(parent, abs(balance), x, y, ShopBoard, digits, 1, alpha);

        if (balance != 0) {
            AddMenuSprite(parent, ShopBoard, CRect_i_(x - 0xC, y, 0xC, 0xC), CRect_i_(u, v, 0xC, 0xC)).modulate.a = MenuAlpha(alpha);
        }
    }
};

// The save screen's boards as they were drawn before their documents, word for word.
struct RetailSave {
    static constexpr RECT number_rect = {.x = 0x88, .y = 0xCA, .width = 0xC, .height = 0x10};

    static int SaveBoardEdgeAlpha(int y, int alpha) {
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

    static void GetSaveBoardAlphaInfo(int x, int width, int &start_alpha, int &end_alpha, int alpha) {
        start_alpha = SaveBoardEdgeAlpha(x, alpha);
        end_alpha = SaveBoardEdgeAlpha(x + width, alpha);
    }

    static ui::node::TextureRect &AddShaded(ui::node::Control &parent, const char *picture, const CRect_i_ &dest, const CRect_i_ &source, int top_alpha,
                                     int bottom_alpha, int grey = 0x80) {
        auto &rect = parent.Add<ui::node::TextureRect>();
        rect.texture = ui::node::MenuPicture(picture);
        rect.region = {static_cast<float>(source.x), static_cast<float>(source.y), static_cast<float>(source.width), static_cast<float>(source.height)};
        // Its rectangle as given: retail draws some a row shorter than their source.
        rect.expand = true;
        rect.SetPlace({static_cast<float>(dest.x), static_cast<float>(dest.y)}, {static_cast<float>(dest.width), static_cast<float>(dest.height)});
        const float level = static_cast<float>(grey) / 128.0f;
        rect.shade = ui::node::Corners::Vertical({level, level, level, static_cast<float>(top_alpha) / 128.0f},
                                                 {level, level, level, static_cast<float>(bottom_alpha) / 128.0f});
        return rect;
    }

    static void AddSaveBoardNumber(ui::node::Control &parent, int number, int right_x, int draw_y, int top_alpha, int bottom_alpha) {
        for (int digits = GetNumberKeta(number); digits > 0; digits--) {
            int       clip_y = draw_y;
            const int digit = number % 10;
            const int width = number_rect.width;
            right_x -= width - 1;
            const int src_x = number_rect.x + width * digit;
            int       src_y = number_rect.y;
            int       height = number_rect.height;
            MenuTextureClip(clip_y, src_y, height, 0, SCREEN_HEIGHT);
            AddShaded(parent, "save", CRect_i_(right_x, clip_y, width, height - 1), CRect_i_(src_x, src_y, width, height), top_alpha, bottom_alpha);
            number /= 10;
        }
    }

    static void AddBoardText(ui::node::Control &parent, std::string text, int x, int y, int alpha, ui::node::HAlign align = ui::node::HAlign::Left) {
        ui::node::Label &label = ui::node::AddGameLabel(parent, std::move(text), static_cast<float>(x), static_cast<float>(y), 1.0f, ui::ColorWhite, align);
        label.modulate.a = static_cast<float>(alpha) / 128.0f;
    }

    static void AddSaveBoard(ui::node::Control &parent, const SAVEDATA_INFO *info, int x, int y, int alpha) {
        if (info == nullptr) {
            return;
        }

        int start_alpha = 0;
        int end_alpha = 0;
        GetSaveBoardAlphaInfo(y, 0x88, start_alpha, end_alpha, alpha);
        AddShaded(parent, "save", CRect_i_(x, y, 0x180, 0x87), CRect_i_(0, 0, 0x180, 0x88), start_alpha, end_alpha);

        int draw_x = x + 0x54;
    #ifdef PAL
        constexpr s8 number_shift[] = {0, 0, 0, 10, 0, 4, 13};
        draw_x += number_shift[GetMenuLangFlag()];
    #endif
        int draw_y = y + 8;
        GetSaveBoardAlphaInfo(y, 0x10, start_alpha, end_alpha, alpha);

        if (info->file_no <= 0) {
            AddBoardText(parent, localize::LocalizeText("save.autosave", "Auto"), draw_x, draw_y - 2, start_alpha, ui::node::HAlign::Right);
        } else {
            // A single digit centred where two fill the tab (the owner's, 2026-12-12): retail's right edge left a gap after "FILE" for files 1 to
            // 9. Wider numbers (the port's further files reach three digits) keep retail's right edge, inside the tab.
            const int step = number_rect.width - 1;
            draw_x += (std::min(GetNumberKeta(info->file_no), 2) - 2) * step / 2;
            AddSaveBoardNumber(parent, info->file_no, draw_x, draw_y, start_alpha, end_alpha);
        }
        if (std::ranges::contains(save::SaveSlots.missing, info->file_no)) {
            AddBoardText(parent, "!", draw_x + 2, draw_y - 2, start_alpha);
        }

        draw_x = x + 0x1A;
        draw_y = y + 0x1C;
        GetSaveBoardAlphaInfo(y, 0x16, start_alpha, end_alpha, alpha);
        // The name's letters, each over its shadow, from the name sheets SaveMenuTextureEnter loads.
        static constexpr std::array<const char *, 4> kNameSheets = {"alphabet", "kata", "hira", "alphabet"};
        for (const SaveBoardNameCell &cell : SaveBoardNameCells(draw_x + 8, draw_y, reinterpret_cast<const s16 *>(info->name))) {
            const char    *sheet = kNameSheets[static_cast<std::size_t>(cell.sheet)];
            const CRect_i_ cell_rect(cell.cell_x, cell.cell_y, 0x16, 0x17);
            AddShaded(parent, sheet, CRect_i_(cell.x + 2, cell.y + 2, 0x16, 0x15), cell_rect, start_alpha, end_alpha, 10);
            AddShaded(parent, sheet, CRect_i_(cell.x, cell.y, 0x16, 0x15), cell_rect, start_alpha, end_alpha);
        }

        // Play time, as hours, minutes and seconds.
        constexpr RECT time_rect = {.x = 0x88, .y = 0xB8, .width = 0xC, .height = 0x12};
        const int      column = x + 0x92;
        draw_x = column + 0xA;
        draw_y = y + 0x36;
        GetSaveBoardAlphaInfo(draw_y, 0x12, start_alpha, end_alpha, alpha);
        int frames = info->play_time;

        if (frames >= 0x1499700) {
            frames = 0x14996C4;
        }

        frames /= 60;
        const int hours = frames / 3600;
        const int minutes = (frames / 60 - hours * 60) % 60;
        const int seconds = frames % 60;

        const std::array<int, 3> parts = {hours, minutes, seconds};
        for (int part = 2; part >= 0; part--) {
            const int value = parts[part];
            AddShaded(parent, "save", CRect_i_(draw_x, draw_y, time_rect.width, time_rect.height),
                      CRect_i_(time_rect.x + time_rect.width * (value / 10), time_rect.y, time_rect.width, time_rect.height), start_alpha, end_alpha);
            AddShaded(parent, "save", CRect_i_(draw_x + time_rect.width, draw_y, time_rect.width, time_rect.height),
                      CRect_i_(time_rect.x + time_rect.width * (value % 10), time_rect.y, time_rect.width, time_rect.height), start_alpha, end_alpha);
            draw_x -= 0x1E;
        }

        const CRect_i_ colon(0x100, 0xB8, 0xC, 0x12);
        GetSaveBoardAlphaInfo(draw_y, 0x12, start_alpha, end_alpha, alpha);
        draw_x = column + 2;
        AddShaded(parent, "save", CRect_i_(draw_x, draw_y, 0xC, 0x12), colon, start_alpha, end_alpha);
        AddShaded(parent, "save", CRect_i_(draw_x - 0x1E, draw_y, 0xC, 0x12), colon, start_alpha, end_alpha);

        draw_x = x + 0x88;
        draw_y = y + 0x52;
        GetSaveBoardAlphaInfo(draw_y, 0x12, start_alpha, end_alpha, alpha);
        AddSaveBoardNumber(parent, info->quest_total, draw_x, draw_y, start_alpha, end_alpha);

        // Row of each map's name on the board texture; a map from 14 on is in the second block.
        const int                            map = info->map_no;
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
        if (map >= 0 && std::cmp_less(map, map_name.size())) {
            const int  name_index = map_name[map];
            const bool second_block = name_index >= 0xE;
            const int  block_index = second_block ? name_index - 0xE : name_index;
            const int  name_u = (block_index / 7) * 0x88;
            const int  name_v = (block_index % 7) * 0x14 + (second_block ? 0x144 : 0xB8);

            draw_x = x + 0x23;
            draw_y = y + 0x63;
            GetSaveBoardAlphaInfo(draw_y, 0x14, start_alpha, end_alpha, alpha);
            AddShaded(parent, "save", CRect_i_(draw_x, draw_y, 0x88, 0x15), CRect_i_(name_u, name_v, 0x88, 0x14), start_alpha, end_alpha);
        }

        // A face for each member of the party, three to a row.
        const int face_x = x + 0xCF;
        draw_x = face_x;
        draw_y = y + 0x1A;
        GetSaveBoardAlphaInfo(draw_y, 0x30, start_alpha, end_alpha, alpha);

        for (int i = 0; i < info->party_size; i++) {
            AddShaded(parent, "save", CRect_i_(draw_x, draw_y, 0x30, 0x31), CRect_i_(i * 0x30, 0x88, 0x30, 0x30), start_alpha, end_alpha);
            draw_x += 0x38;

            if (i == 2) {
                draw_x = face_x;
                draw_y += 0x34;
                GetSaveBoardAlphaInfo(draw_y, 0x30, start_alpha, end_alpha, alpha);
            }
        }
    }

    static void AddNewFileBoard(ui::node::Control &parent, int x, int y) {
        int start_alpha = 0;
        int end_alpha = 0;

        if (y % 2 != 0) {
            y++;
        }

        // Top edge: two corners and the run between them.
        GetSaveBoardAlphaInfo(y, 0x10, start_alpha, end_alpha, 0x80);
        AddShaded(parent, "save", CRect_i_(x, y, 0x10, 0xF), CRect_i_(0x120, 0x88, 0x10, 0x10), start_alpha, end_alpha);
        AddShaded(parent, "save", CRect_i_(x + 0x170, y, 0x10, 0xF), CRect_i_(0x140, 0x88, 0x10, 0x10), start_alpha, end_alpha);
        AddShaded(parent, "save", CRect_i_(x + 0x10, y, 0x160, 0xF), CRect_i_(0x130, 0x88, 0x10, 0x10), start_alpha, end_alpha);

        // Bottom edge.
        GetSaveBoardAlphaInfo(y + 0x78, 0x10, start_alpha, end_alpha, 0x80);
        AddShaded(parent, "save", CRect_i_(x, y + 0x78, 0x10, 0xF), CRect_i_(0x120, 0xA8, 0x10, 0x10), start_alpha, end_alpha);
        AddShaded(parent, "save", CRect_i_(x + 0x170, y + 0x78, 0x10, 0xF), CRect_i_(0x140, 0xA8, 0x10, 0x10), start_alpha, end_alpha);
        AddShaded(parent, "save", CRect_i_(x + 0x10, y + 0x78, 0x160, 0xF), CRect_i_(0x130, 0xA8, 0x10, 0x10), start_alpha, end_alpha);

        // Sides.
        GetSaveBoardAlphaInfo(y + 0x10, 0x68, start_alpha, end_alpha, 0x80);
        AddShaded(parent, "save", CRect_i_(x, y + 0xF, 0x10, 0x69), CRect_i_(0x120, 0x98, 0x10, 0x10), start_alpha, end_alpha);
        AddShaded(parent, "save", CRect_i_(x + 0x170, y + 0xF, 0x10, 0x69), CRect_i_(0x140, 0x98, 0x10, 0x10), start_alpha, end_alpha);

        // "New file".
        GetSaveBoardAlphaInfo(y + 0x35, 0x1E, start_alpha, end_alpha, 0x80);
        static constexpr std::array<s8, 7> label_inset = {64, 64, 64, 64, 38, 64, 64};
        const int label_x = 0xC0 - label_inset[static_cast<std::size_t>(GetMenuLangFlag())];
        AddShaded(parent, "save", CRect_i_(x + label_x, y + 0x35, 0x74, 0x1E), CRect_i_(0x10C, 0xB8, 0x74, 0x1E), start_alpha, end_alpha);
    }
};

// The Register Name screen's keyboard and frame as they were drawn before their documents, word for word, on sheets and a state of its own.
struct RetailName {
    enum { NAME_INPUT_KATAKANA, NAME_INPUT_HIRAGANA, NAME_INPUT_ALPHABET, NAME_INPUT_SYMBOL };
    enum { NAME_TAB_OK = 5 };
    enum class NameSelectState { Idle, TabFlash };
    struct State {
        int             input_mode;
        int             pushed_tab;
        int             language;
        int             frame;
        NameSelectState state;
    };
    inline static State     NameSelect;
    inline static CTexture *NameTemp = nullptr;
    inline static CTexture *HiraTex = nullptr;
    inline static CTexture *KataTex = nullptr;
    inline static CTexture *AlphaTex = nullptr;
    inline static CTexture *EuroTex = nullptr;

    static void AddEuroSpecialFont(ui::node::Control &parent, int x, int y, int language, int brightness, int blend_mode) {
        EuroTex = TexManager.GetTexture("euro", -1);

        for (int row = 0; row < 2; row++) {
            for (int column = 0; column < 13; column++) {
                int key = column + row * 13;

                if (key >= 26) {
                    break;
                }

                int char_code = menu_euro_codetbl[language][0][key] - 0x104;

                if (char_code == -2) {
                    break;
                }

                if (char_code >= 0) {
                    int cell_x = (char_code % 10) * 22;
                    int cell_y = (char_code / 10) * 22;
                    int key_x = x + column * 34;
                    int key_y = y + row * 26;
                    AddMenuSpriteColoured(parent, EuroTex, CRect_i_(key_x + 1, key_y + 1, 22, 22), CRect_i_(cell_x, cell_y, 22, 23), 0, 0, 0, (blend_mode * 80) >> 7);
                    AddMenuSpriteColoured(parent, EuroTex, CRect_i_(key_x, key_y, 22, 22), CRect_i_(cell_x, cell_y, 22, 23), static_cast<u8>(brightness), static_cast<u8>(brightness), static_cast<u8>(brightness), blend_mode);
                }
            }
        }
    }

    static s16 Get_NameTemp_PutX(int language, int tab) {
        s16 tab_x[7][11] = {
            {40, 125, 209, 261, 311, 378, 40, 74, 111, 168, 223},
            {0,  0,   40,  223, 303, 384, 40, 74, 111, 168, 223},
            {0,  0,   40,  144, 303, 384, 40, 74, 111, 168, 223},
            {0,  0,   40,  140, 303, 384, 40, 74, 111, 168, 223},
            {0,  0,   40,  150, 303, 384, 40, 74, 111, 168, 223},
            {0,  0,   40,  142, 303, 384, 40, 74, 111, 168, 223},
            {0,  0,   40,  132, 283, 384, 40, 74, 111, 168, 223},
        };
        return tab_x[language][tab];
    }

    static void AddNameTemplete(ui::node::Control &parent, int x, int y, int brightness, int blend_mode) {
        int input_mode = NameSelect.input_mode;
        int pushed_tab = NameSelect.pushed_tab;
        int draw_x = 0;
        int draw_y = 0;
        int tex_u = 0;
        int tex_v = 0;
        int i = 0;
        int key_x = 0;
        int key_y = 0;
        s16 key_count[4] = {89, 88, 52, 40};

        AddMenuSpriteColoured(parent, NameTemp, CRect_i_(x, y, 0x200, 0x100), CRect_i_(0, 0, 0x200, 0x100), brightness, brightness, brightness, blend_mode);

        int language = NameSelect.language;
        int tab_height = 0x18;
        u8  tab_width[7][11] = {
            {78, 78, 44,  44,  60, 52, 24, 24, 48, 48, 112},
            {0,  0,  176, 75,  74, 70, 24, 24, 48, 48, 112},
            {0,  0,  96,  155, 74, 70, 24, 24, 48, 48, 112},
            {0,  0,  92,  159, 76, 70, 24, 24, 48, 48, 112},
            {0,  0,  103, 148, 74, 70, 24, 24, 48, 48, 112},
            {0,  0,  94,  157, 75, 70, 24, 24, 48, 48, 112},
            {0,  0,  86,  145, 95, 70, 24, 24, 48, 48, 112},
        };

        if (NameSelect.state == NameSelectState::TabFlash) {
            draw_x = x + Get_NameTemp_PutX(language, pushed_tab);
            draw_y = y + 6 + (pushed_tab / 6) * 27;

            tex_u = 0;

            if (pushed_tab < 6) {
                i = 0;
                tex_v = 0x148;
            } else {
                i = 6;
                tex_v = 0x160;
            }

            for (; i < pushed_tab; i++) {
                tex_u += tab_width[language][i];
            }

            if (pushed_tab == NAME_TAB_OK) {
                draw_y += 4;
                tab_height = 0x28;
            }

            AddMenuSpriteColoured(parent, NameTemp, CRect_i_(draw_x, draw_y, tab_width[language][pushed_tab], tab_height), CRect_i_(tex_u, tex_v, tab_width[language][pushed_tab], tab_height), brightness, brightness, brightness, blend_mode);
        }

        draw_x = x + Get_NameTemp_PutX(language, input_mode);
        draw_y = y + 6;

        for (i = 0, tex_u = 0; i < input_mode; i++) {
            tex_u += tab_width[language][i];
        }

        AddMenuSpriteColoured(parent, NameTemp, CRect_i_(draw_x, draw_y, tab_width[language][input_mode], 0x18), CRect_i_(tex_u, 0x148, tab_width[language][input_mode], 0x18), brightness, brightness, brightness, blend_mode);

        int       base_x = x + 0x38;
        int       base_y = y + 0x54;
        CTexture *texture = nullptr;

        draw_y = base_y;

        if (input_mode == NAME_INPUT_KATAKANA) {
            texture = KataTex;
        }

        if (input_mode == NAME_INPUT_HIRAGANA) {
            texture = HiraTex;
        }

        switch (input_mode) {
            case NAME_INPUT_KATAKANA:
            case NAME_INPUT_HIRAGANA:
                draw_x = base_x - 8;

                for (int key = 0; key < key_count[input_mode]; key++) {
                    tex_u = (key % 10) * 22;
                    tex_v = (key / 10) * 22;

                    CRect_i_ tex_rect(tex_u, tex_v, 22, 23);

                    AddMenuSpriteColoured(parent, texture, CRect_i_(draw_x + 1, draw_y + 1, 22, 22), tex_rect, 0, 0, 0, (blend_mode * 0x50) >> 7);
                    AddMenuSpriteColoured(parent, texture, CRect_i_(draw_x, draw_y, 22, 22), tex_rect, brightness, brightness, brightness, blend_mode);

                    if (key < 0x23 && key != 0x1D) {
                        draw_x += 0x26;

                        if (key % 5 == 4) {
                            draw_x -= 0xBE;
                            draw_y += 0x1A;
                        }
                    } else if (key >= 0x50) {
                        draw_y += 0x1A;
                    } else {
                        switch (key) {
                            case 0x1D:
                                draw_x = base_x + 0xCA;
                                draw_y = base_y;
                                break;
                            case 0x23:
                            case 0x24:
                            case 0x2B:
                            case 0x2C:
                                draw_x += 0x4C;
                                break;
                            case 0x31:
                                draw_x -= 0x72;
                                draw_y += 0x1A;
                                break;
                            case 0x25:
                            case 0x2A:
                            case 0x2D:
                                draw_x -= 0x98;
                                draw_y += 0x1A;
                                break;
                            case 0x36:
                                draw_y = base_y;

                                if (input_mode == NAME_INPUT_KATAKANA) {
                                    key = 0x50;
                                }

                                if (input_mode == NAME_INPUT_HIRAGANA) {
                                    key = 0x4F;
                                }

                                [[fallthrough]];
                            default:
                                draw_x += 0x26;
                                break;
                        }
                    }
                }

                break;
            case NAME_INPUT_ALPHABET:
                draw_x = base_x - 0xE;

                // The European keyboards move up to make room for their accented rows.
                if (NameSelect.language > LANG_ENGLISH_UK) {
                    base_y += euro_code_linelimmit[NameSelect.language - 2] * -3;
                }

                for (int key = 0; key < 0x34; key++) {
                    tex_u = (key % 10) * 22;
                    tex_v = (key / 10) * 22;

                    CRect_i_ tex_rect(tex_u, tex_v, 22, 23);
                    key_x = draw_x + (key % 13) * 34;

                    key_y = base_y + (key / 13) * 26;
                    AddMenuSpriteColoured(parent, AlphaTex, CRect_i_(key_x + 1, key_y + 1, 22, 22), tex_rect, 0, 0, 0, (blend_mode * 0x50) >> 7);
                    AddMenuSpriteColoured(parent, AlphaTex, CRect_i_(key_x, key_y, 22, 22), tex_rect, brightness, brightness, brightness, blend_mode);
                }

                if (NameSelect.language > LANG_ENGLISH_UK) {
                    AddEuroSpecialFont(parent, draw_x, key_y + 26, NameSelect.language - 2, brightness, blend_mode);
                }

                break;
            case NAME_INPUT_SYMBOL:
                for (int key = 0; key < key_count[3]; key++) {
                    int cell_no = menu_kigoutbl[key] + 2;

                    if (cell_no >= 0) {
                        tex_u = (cell_no % 10) * 22;
                        tex_v = (cell_no / 10) * 22 + 0x6E;
                        key_x = base_x + (key % 10) * 38;
                        key_y = base_y + (key / 10) * 26;
                        AddMenuSpriteColoured(parent, AlphaTex, CRect_i_(key_x, key_y, 22, 22), CRect_i_(tex_u, tex_v, 22, 23), brightness, brightness, brightness, blend_mode);
                    }
                }

                break;
            default:
                break;
        }
    }

    static void AddNameRegiWaku(ui::node::Control &parent, int x, int y, int size, int brightness, int blend_mode) {
        float inset = 0.1f * (NameSelect.frame % 29);
        int   edge[4];

        edge[0] = x + inset;
        edge[1] = y + inset;
        edge[2] = x + size - inset;
        edge[3] = y + size - inset;
        s16 corner[4][2] = {
            {edge[0], edge[1]},
            {edge[2], edge[1]},
            {edge[0], edge[3]},
            {edge[2], edge[3]}
        };
        s16 cell[4][2] = {
            {480, 296},
            {496, 296},
            {480, 312},
            {496, 312}
        };

        for (int corner_no = 0; corner_no < 4; corner_no++) {
            AddMenuSpriteColoured(parent, NameTemp, CRect_i_(corner[corner_no][0], corner[corner_no][1], 12, 12), CRect_i_(cell[corner_no][0], cell[corner_no][1], 16, 16), static_cast<u8>(brightness), static_cast<u8>(brightness), static_cast<u8>(brightness), blend_mode);
        }
    }
};

// The weapon menu's abilities and the Escape Powder's plate as they were drawn before their documents, word for word, the trees of them.
struct RetailPlates {
    static void Abilities(int x, int y, int option_flags, int option_count, int alpha) {
        int row_y = y;
        int option = 0;
        row_y -= option_count * 10;
        CRect_i_  left(0x20, 0x80, 0x20, 0x18);
        CRect_i_  middle(0x40, 0x80, 0x14, 0x18);
        CRect_i_  right(0x78, 0x80, 0x8, 0x18);
        CRect_i_  icon_src(0xEC, 0x50, 0x14, 0x14);
        CTexture *face = TexManager.GetTexture("charaface", -1);
        DrawMenuTree([&](ui::node::Control &parent) {
            AddMenuSprite(parent, PerBoardTex, CRect_i_(x + 0x1E, row_y - 0x17, 0x52, 0x17), CRect_i_(0x80, 0x68, 0x52, 0x18)).modulate.a = MenuAlpha(alpha);
            AddMenuSprite(parent, PerBoardTex, CRect_i_(x - 0x24, y - 10, 0x20, 0x20), CRect_i_(0x80, 0x80, 0x20, 0x20)).modulate.a = MenuAlpha(alpha);

            for (option = 1; option <= 13; option++) {
                if (option == 8) {
                    icon_src.x -= icon_src.width;
                }

                if (option_flags & (1 << option)) {
                    if (IsWeaponOptionGoodOrBad(option)) {
                        left.y = middle.y = right.y = 0x80;
                    } else {
                        left.y = middle.y = right.y = 0x68;
                    }

                    int icon = option;

                    if (option > 7) {
                        icon = option - 7;
                    }

                    if (option == 8 && icon == 1) {
                        icon++;
                    }

                    if (option == 9 && icon == 2) {
                        icon--;
                    }

                    icon_src.y = icon_src.height * (icon - 1) + 0x50;
                    AddMenuSprite(parent, PerBoardTex, CRect_i_(x, row_y, left.width, left.height), left).modulate.a = MenuAlpha(alpha);
                    AddMenuSprite(parent, PerBoardTex, CRect_i_(x + left.width, row_y, 100, middle.height), middle).modulate.a = MenuAlpha(alpha);
                    AddMenuSprite(parent, PerBoardTex, CRect_i_(x + left.width + 100, row_y, right.width, right.height), right).modulate.a = MenuAlpha(alpha);
                    AddMenuSprite(parent, face, CRect_i_(x + 2, row_y + 2, 0x14, 0x15), icon_src).modulate.a = MenuAlpha(alpha);
                    row_y += left.height;
                }
            }
        });
    }

    inline static int     BtlMenuNowLang = 0;
    inline static int     held = 0;
    static int            GetNowItemNum(int, ITEM_PACK *) { return held; }
    static constexpr RECT NumberSprite[2] = {{0, 176, 12, 12}, {0, 158, 12, 18}};
    static void           EscapeItem(int x, int y, int alpha) {
        float widths[7] = {8.6f, 9.0f, 9.0f, 11.0f, 9.0f, 9.0f, 9.0f};
        int   u = 0;
        int   v = 0;
        float height = 1.0f;
        int   row_y = y + 0x10;
        DrawMenuTree([&](ui::node::Control &parent) {
            AddMenuHelpWin(parent, x, y, widths[BtlMenuNowLang], height, alpha);
            AddMenuReload(parent, BtlMenuReadBlock);

            if (PerBoardTex == nullptr) {
                PerBoardTex = TexManager.GetTexture("perbrd", -1);
            }

            int money = static_cast<CUserStatus *>(BtlMenuStatusPt)->money;
            AddCommonMoneyBoard(parent, x, y - 0x1E, money, alpha);
            s8        shift[7] = {0, 0, 0, 34, 0, 0, 0};
            int       count = GetNowItemNum(ITEM_ESCAPE_POWDER, MenuItemPackPt);
            CTexture *icon = RetCTex(0xAF, u, v);
            AddMenuSprite(parent, icon, CRect_i_(x + 0x14, row_y, 0x20, 0x20), CRect_i_(u, v, 0x20, 0x20)).modulate.a = MenuAlpha(alpha);
            AddMenuSprite(parent, BtStatus, CRect_i_(x + 0x86 + shift[BtlMenuNowLang], row_y + 8, 0x10, 0x10), CRect_i_(0x60, 0x58, 0x10, 0x10)).modulate.a =
                MenuAlpha(alpha);
            int number_x = x + 0xA2 + shift[BtlMenuNowLang];
            number_x += GetNumberKeta(count) * 6;
            AddMenuNumber(parent, count, number_x, row_y + 8, StayTex, NumberSprite[1], 2, alpha);
        });
    }
};

// The widgets the old code drew its screens' own pictures with, word for word: a region of a picture, cut to rows, a number in a picture's digits, a
// screen's own corners, and its own hand.
using ui::ClippedRows;
using ui::Rect;
namespace node = ui::node;

struct RetailPicture {
    static void Draw(CTexture *texture, const Rect &destination, const Rect &source, int alpha) {
        DrawMenuTree([&](node::Control &parent) {
            AddMenuSprite(parent, texture, CRect_i_(destination.x, destination.y, destination.w, destination.h), CRect_i_(source.x, source.y, source.w, source.h))
                .modulate.a = MenuAlpha(static_cast<unsigned char>(alpha));
        });
    }

    static void DrawColumn(CTexture *texture, int x, int y, float length, const Rect &cap_source, int alpha) {
        Rect source = cap_source;
        Draw(texture, Rect(x, y, source.w, source.h), source, alpha);
        source.y += source.h;
        Draw(texture, Rect(x, y + source.h, source.w, static_cast<int>(length)), source, alpha);
        source.y += source.h;
        Draw(texture, Rect(x, static_cast<int>(static_cast<float>(y + source.h) + length), source.w, source.h), source, alpha);
    }

    static void DrawClipped(CTexture *texture, const Rect &destination, const Rect &source, int top, int bottom, int alpha) {
        const ClippedRows rows = ClippedRows::Clip(destination.y, source.y, source.h, top, bottom);
        if (rows.y >= bottom) {
            return;
        }
        Draw(texture, Rect(destination.x, rows.y, destination.w, rows.height + destination.h - source.h), Rect(source.x, rows.source, source.w, rows.height),
             alpha);
    }
};

struct RetailPictureNumber {
    static void Draw(int value, int right_x, int y, CTexture *texture, const Rect &digits, int overlap, int alpha) {
        const RECT rect = {digits.x, digits.y, digits.w, digits.h};
        DrawMenuNumber(value, right_x, y, texture, rect, overlap, alpha);
    }

    static void DrawClipped(int value, int right_x, int y, CTexture *texture, const Rect &digits, int overlap, int top, int bottom, int alpha) {
        const RECT rect = {digits.x, digits.y, digits.w, digits.h};
        DrawMenuNumber(value, right_x, y, rect, texture, overlap, top, bottom, alpha);
    }
};

struct RetailScreenCorners {
    static void Draw(CTexture *texture, const Rect &corner, int left, int top, int right, int bottom, int alpha) {
        const int w = corner.w;
        const int h = corner.h;
        RetailPicture::Draw(texture, Rect(left, top, w, h), corner, alpha);
        RetailPicture::Draw(texture, Rect(right, top, w, h), corner.Offset(w, 0), alpha);
        RetailPicture::Draw(texture, Rect(left, bottom, w, h), corner.Offset(0, h), alpha);
        RetailPicture::Draw(texture, Rect(right, bottom, w, h), corner.Offset(w, h), alpha);
    }
};

struct RetailScreenHand {
    static void Draw(float m_x, float m_y, CTexture *texture, const Rect &source, int shadow_dx, int shadow_dy, int alpha) {
        const CRect_i_ src(source.x, source.y, source.w, source.h);
        float          pointer_x = 0.0f;
        float          pointer_y = 0.0f;
        if (MenuPointerHand(pointer_x, pointer_y)) {
            const int x = static_cast<int>(pointer_x);
            const int y = static_cast<int>(pointer_y);
            DrawMenuTree([&](node::Control &parent) {
                AddMenuSpriteColoured(parent, texture, CRect_i_(x + shadow_dx, y + shadow_dy, source.w, source.h), src, 0, 0, 0, static_cast<unsigned char>(alpha));
                AddMenuSpriteColoured(parent, texture, CRect_i_(x, y, source.w, source.h), src, 0x80, 0x80, 0x80, static_cast<unsigned char>(alpha));
            });
            return;
        }
        const int x = static_cast<int>(m_x);
        const int y = static_cast<int>(m_y);
        DrawObjectVibe(x + shadow_dx, y + shadow_dy, texture, src, 0, alpha);
        DrawObjectVibe(x, y, texture, src, 0x80, alpha);
    }
};

// Where the ring's and the Georama menu's icons rest, and the hand beside each, as they were worked out before their documents, word for word.
struct RetailIconPlaces {
    static constexpr int ICON_MAX = 6;
    inline static int    icon_count = ICON_MAX;
    static int           GetEditMenuMax() { return icon_count; }

    static void GetMainRingIconTarget(int index, float &out_x, float &out_y) {
        const int next = index + 1;
        int       target_x = next * 16 + 80;
        const int target_y = index * 40 + 54;
        if (next > 4) {
            target_x -= ((index - 4) << 5) + 16;
        }

        out_x = static_cast<float>(target_x);
        out_y = static_cast<float>(target_y);
    }

    static std::array<u8, ICON_MAX> GetEditMenuIconRestX(int icon_max) {
        std::array<u8, ICON_MAX> rest_x = {0x50, 0x60, 0x70, 0x80, 0x80, 0x70};

        if (icon_max == 5) {
            constexpr std::array<u8, 5> five_rest_x = {0x50, 0x60, 0x70, 0x80, 0x70};
            std::ranges::copy(five_rest_x, rest_x.begin());
        }

        return rest_x;
    }

    static void IconCursorTarget(int selection, float &x, float &y) {
        int icon_max = GetEditMenuMax();
        x = 48.0f + 16.0f * static_cast<float>(selection);

        if (icon_max == 6) {
            if (selection == icon_max - 2) {
                x -= 16.0f;
            }

            if (selection == icon_max - 1) {
                x -= 48.0f;
            }
        }

        if (icon_max == 5 && selection == icon_max - 1) {
            x -= 32.0f;
        }

        y = 76.0f + 40.0f * static_cast<float>(selection);
    }
};

// The floor select's board as it was drawn before its document, word for word.
struct RetailFloorSelect {
    static constexpr std::array<int, 7> maxFloorTbl__4 = {15, 17, 18, 18, 15, 25, 100};
    static constexpr int                kRowStride = 0x28;
    inline static CTexture             *DunLogBoard = nullptr;
    inline static CTexture             *DunLogBoard2 = nullptr;

    static void DunEnterBoardWaku(int x, int y, int alpha) {
        RetailPicture::Draw(DunLogBoard, ui::Rect(x, y - 1, 0x20, 0xFA), ui::Rect(0, 0, 0x20, 0xF8), alpha);
        RetailPicture::Draw(DunLogBoard, ui::Rect(x + 0x20, y, 0x1CC, 0x20), ui::Rect(0x20, 0, 0x1B8, 0x20), alpha);
        RetailPicture::Draw(DunLogBoard, ui::Rect(x + 0x1EC, y - 1, 0x28, 0xFA), ui::Rect(0x1D8, 0, 0x28, 0xF8), alpha);
        RetailPicture::Draw(DunLogBoard, ui::Rect(x + 0x20, y + 0xD9, 0x1CC, 0x20), ui::Rect(0x20, 0xD8, 0x1B8, 0x20), alpha);

        // The scroll bar eases toward the list's scroll position and shrinks with a longer list.
        const int count = std::max<int>(DEnterMenu.floor_count, 5);

        int draw_x = x + 0x1FC;
        int draw_y = static_cast<int>(DEnterMenu.scroll_bar_y += (static_cast<int>(32.0f + y + 108.0f * DEnterMenu.scroll_top / count) - DEnterMenu.scroll_bar_y) / 4.0f);
        int height = static_cast<int>(540.0f / count);

        while (y + 0x98 < draw_y + (height + 8)) {
            height--;
        }

        RetailPicture::DrawColumn(DunLogBoard, draw_x, draw_y, static_cast<float>(height), ui::Rect(0x60, 0x60, 8, 4), alpha);

        draw_x = x + 0x28;
        draw_y = y - 0x14;
        const int dungeon = DEnterMenu.dungeon;
        const int icon = std::min(dungeon, 5);

        const int u = (icon / 3) << 8;
        const int v = (icon % 3) * 40 + 0x100;

        if (dungeon == 6) {
            RetailPicture::Draw(DunLogBoard, ui::Rect(draw_x, draw_y, 0x80, 0x23), ui::Rect(0x20, 0x80, 0x80, 0x24), alpha);
            RetailPicture::Draw(DunLogBoard, ui::Rect(draw_x + 0x80, draw_y, 0x80, 0x23), ui::Rect(0x20, 0xA4, 0x80, 0x24), alpha);
        } else {
            RetailPicture::Draw(DunLogBoard, ui::Rect(draw_x, draw_y, 0x100, 0x28), ui::Rect(u, v, 0x100, 0x28), alpha);
        }
    }

    static void DunEnterBoard(int x, int y, int alpha) {
        float     lane = x;
        const int top = y + 0x19;
        const int bottom = y + 0xEF;
        const int target = y + 0x1C - DEnterMenu.scroll_top * kRowStride;
        const int step = static_cast<int>(static_cast<float>(target) - DEnterMenu.list_y);
        DEnterMenu.list_y += step >> 2;

        if (std::abs(step) < 2) {
            DEnterMenu.list_y = target;
        }

        int            row_y = static_cast<int>(DEnterMenu.list_y);
        const int      dim = (alpha * 80) >> 7;
        int            rule_x = static_cast<int>(32.0f + lane);
        const ui::Rect rule_source(0x20, 0x20, 0x28, 7);

        if (DEnterMenu.scroll_top == 0) {
            RetailPicture::Draw(DunLogBoard, ui::Rect(rule_x - 10, 0x73, 10, 3), rule_source, dim);

            for (int segment = 0; segment < 11; segment++) {
                RetailPicture::Draw(DunLogBoard, ui::Rect(rule_x, 0x73, 0x28, 3), rule_source, dim);
                rule_x += 0x28;
            }

            RetailPicture::Draw(DunLogBoard, ui::Rect(rule_x, 0x73, 10, 3), rule_source, dim);
        }

        const int column_x = x + 0x20;

        for (int i = 0; i < 100; i++) {
            lane = column_x;

            if (!(row_y < bottom)) {
                break;
            }

            if (row_y + kRowStride <= top) {
                row_y += kRowStride;
                continue;
            }

            RetailPicture::DrawClipped(DunLogBoard, ui::Rect(static_cast<int>(lane - 10.0f), row_y, 10, kRowStride), ui::Rect(0x20, 0x20, 10, kRowStride), top,
                                     bottom, dim);

            for (int segment = 0; segment < 12; segment++) {
                RetailPicture::DrawClipped(DunLogBoard, ui::Rect(static_cast<int>(lane), row_y, 0x28, kRowStride), ui::Rect(0x20, 0x20, 0x28, kRowStride), top,
                                         bottom, dim);
                lane += 40.0f;
            }

            RetailPicture::DrawClipped(DunLogBoard, ui::Rect(static_cast<int>(lane), row_y, 10, kRowStride), ui::Rect(0x20, 0x20, 10, kRowStride), top, bottom,
                                     dim);

            if (DEnterMenu.floor_count - 1 < i) {
                row_y += kRowStride;
                continue;
            }

            DrawDunEnterFloorName(column_x, row_y + 4, i + 1, top, bottom, alpha);
            const int dungeon = DEnterMenu.dungeon;
            const int max_floor = maxFloorTbl__4[dungeon];

            if (i == max_floor - 1) {
                RetailPicture::DrawClipped(DunLogBoard, ui::Rect(column_x + 0x82, row_y + 6, 0xDC, 0x18), ui::Rect(0xFC, dungeon * 24 + 0x20, 0xDC, 0x18), top,
                                         bottom, alpha);
            } else if (dungeon < 6) {
                int       draw_x = column_x + 0x72;
                const int remaining = static_cast<u8>(DEnterMenu.max_atra[i]) - static_cast<u8>(DEnterMenu.collected_atra[i]);

                for (int mark = 0; mark < remaining; mark++) {
                    RetailPicture::DrawClipped(DunLogBoard, ui::Rect(draw_x, row_y, 0x20, 0x20), ui::Rect(0x48, 0x20, 0x20, 0x20), top - 10, bottom, alpha);
                    draw_x += 0x1A;
                }

                const int collected = static_cast<u8>(DEnterMenu.collected_atra[i]);

                for (int mark = 0; mark < collected; mark++) {
                    RetailPicture::DrawClipped(DunLogBoard, ui::Rect(draw_x, row_y, 0x20, 0x20), ui::Rect(0x68, 0x20, 0x20, 0x20), top - 10, bottom, alpha);
                    draw_x += 0x1A;
                }
            }

            row_y += kRowStride;
        }

            row_y = static_cast<int>(DEnterMenu.list_y);
        row_y--;

        for (int floor = 0; floor < 100; floor++) {
            if (floor == maxFloorTbl__4[DEnterMenu.dungeon] - 1) {
                break;
            }

            if (DEnterMenu.floor_count - 1 < floor) {
                continue;
            }

            if (row_y < bottom) {
                DrawGetAtoraNumBoard(floor, x + 0x16E, row_y, top, bottom, alpha);
            }

            row_y += kRowStride;
        }

        DunEnterBoardWaku(x, y, alpha);
    }

    static void DrawEnemyNum(int x, int y, int top, int bottom, int number, int alpha) {
        for (int digits = GetNumberKeta(number); 0 < digits; digits--) {
            x -= 11;
            // Retail draws each digit a row shorter than its picture.
            RetailPicture::DrawClipped(DunLogBoard, ui::Rect(x, y, 12, 11), ui::Rect((number % 10) * 12 + 0x20, 0x48, 12, 12), top, bottom, alpha);
            number /= 10;
        }
    }

    static int KillCountX(int x) {
        return x + 0x36;
    }

    static void DrawGetAtoraNumBoard(int floor, int x, int y, int top, int bottom, int alpha) {
        if (!(top < y + 0x24) || bottom <= y) {
            return;
        }

        RetailPicture::DrawClipped(DunLogBoard, ui::Rect(x, y, 0x2B, 0x24), ui::Rect(0x88, 0x20, 0x2B, 0x24), top, bottom, alpha);

        if (top < y + 8) {
            DrawDunNumberClip(x + 5, y + 8, top, bottom, static_cast<u8>(DEnterMenu.collected_atra[floor]), alpha);
        }

        DrawDunNumberClip(x + 0x1B, y + 0x10, top, bottom, static_cast<u8>(DEnterMenu.max_atra[floor]), alpha);
        const int kills = DEnterMenu.kills[floor];
        x = KillCountX(x);
        RetailPicture::DrawClipped(DunLogBoard, ui::Rect(x, y + 1, 0x1E, 0x23), ui::Rect(0xB3, 0x20, 0x1E, 0x23), top, bottom, alpha);

        if (y + 0x10 < bottom - 4) {
            DrawEnemyNum(x + 0x44, y + 0x10, top, bottom - 6, kills, alpha);
        }
    }

    static void DrawDunNumberClip(int x, int y, int top, int bottom, int digit, int alpha) {
        RetailPicture::DrawClipped(DunLogBoard, ui::Rect(x, y, 12, 12), ui::Rect(digit * 12 + 0x20, 0x48, 12, 12), top, bottom, alpha);
    }

    static void DrawDunEnterFloorName(int x, int y, int floor, int top, int bottom, int alpha) {
        if (y < bottom) {
            int u = 0;
            int source = DEnterMenu.dungeon * 32;

            if (DEnterMenu.dungeon >= 6) {
                u = 0x80;
                source = (DEnterMenu.dungeon - 6) * 32;
            }

            // Retail draws the name when what is left of it reaches top, and the floor's number by the
            // name's clipped height measured from the unclipped y.
            const int height = ui::ClippedRows::Clip(y, source, 0x1C, top, bottom).height;

            if (y + 0x1C >= top) {
                RetailPicture::DrawClipped(DunLogBoard2, ui::Rect(x, y, 0x70, 0x1C), ui::Rect(u, source, 0x70, 0x1C), top, bottom, alpha);
            }

            if (DEnterMenu.dungeon == 5) {
                floor = BtGetFloorLevel(floor - 1);
            }

            int offset = 0;

            if (floor < 10) {
                offset = -6;
            }

            if (DEnterMenu.dungeon == 5 || DEnterMenu.dungeon == 6) {
                if (floor < 10) {
                    offset = -12;
                }

                if (floor >= 10 && floor < 100) {
                    offset = -6;
                }

                if (floor >= 100) {
                    offset = 0;

                    if (DEnterMenu.dungeon == 6 && GetMenuLangFlag() > LANG_JAPANESE) {
                        offset += 8;
                    }
                }
            }

            s8 name_width[7][7] = {
                {0x50, 0x6E, 0x48, 0x68, 0x38, 0x30, 0x50},
                {0x52, 0x68, 0x60, 0x60, 0x38, 0x30, 0x64},
                {0x52, 0x68, 0x60, 0x60, 0x38, 0x30, 0x64},
                {0x52, 0x68, 0x60, 0x62, 0x38, 0x30, 0x66},
                {0x5C, 0x68, 0x60, 0x60, 0x2E, 0x30, 0x64},
                {0x52, 0x68, 0x60, 0x60, 0x38, 0x30, 0x64},
                {0x52, 0x68, 0x60, 0x60, 0x38, 0x50, 0x64},
            };
            x = offset + (x + name_width[GetMenuLangFlag()][static_cast<int>(DEnterMenu.dungeon)]);

            if (y + height >= top) {
                RetailPictureNumber::DrawClipped(floor, x, y, DunLogBoard2, ui::Rect(0, 0xC0, 0x10, 0x1C), 0, top, bottom, alpha);
            }
        }
    }

    static void Cursor(int alpha) {
        const int cursor_y = (DEnterMenu.selected_floor - DEnterMenu.scroll_top) * 40 + 0x74;
        static int  DunWakuCnt = 0;
        const float wave = 0.2f * DunWakuCnt;
        const int   left = 94.0f + wave;
        const int   top = cursor_y + wave;
        const int   right = 204.0f - wave;
        const int   bottom = (cursor_y + 0x18) - wave;
        RetailScreenCorners::Draw(DunLogBoard, ui::Rect(0x40, 0x60, 0x10, 0x10), left, top, right, bottom, alpha);
        DunWakuCnt++;

        if (DunWakuCnt < 0 || DunWakuCnt >= 30) {
            DunWakuCnt = 0;
        }

        RetailScreenHand::Draw(70.0f, static_cast<float>(cursor_y), DunLogBoard, ui::Rect(0x20, 0x60, 0x20, 0x20), 3, 2, alpha);
    }
};

// The title's, the opening's and the attract's pictures as they were drawn before their documents, word for word.
struct RetailTitle {
    static CRect_i_ Rect(const CRect<int> &rect) { return CRect_i_(rect.x, rect.y, rect.w, rect.h); }

    static void DrawTitleTree(const std::function<void(ui::node::Control &)> &build) { DrawMenuTree([&](ui::node::Control &parent) { build(parent); }); }

    static ui::node::TextureRect &AddTitleSprite(ui::node::Control &parent, CTexture *texture, const CRect<int> &screen, const CRect<int> &texel,
                                          unsigned char alpha) {
        return AddMenuSpritePlain(parent, texture, Rect(screen), Rect(texel), alpha);
    }

    static ui::node::TextureRect &AddTitleSprite(ui::node::Control &parent, CTexture *texture, const CRect_i_ &screen, const CRect_i_ &texel, unsigned char alpha) {
        return AddMenuSpritePlain(parent, texture, screen, texel, alpha);
    }

    static void Logo(int fade) {
        DrawTitleTree([&](ui::node::Control &parent) {
            AddTitleSprite(parent, TexManager.GetTexture("main", -1), CRect_i_(0, 62, 288, 170), CRect_i_(0, 0, 288, 170), static_cast<u_char>(fade));
            AddTitleSprite(parent, TexManager.GetTexture("main", -1), CRect_i_(288, 112, 72, 190), CRect_i_(288, 50, 72, 190), static_cast<u_char>(fade));
            AddTitleSprite(parent, TexManager.GetTexture("main", -1), CRect_i_(360, 142, 412, 160), CRect_i_(360, 80, 412, 160), static_cast<u_char>(fade));
        });
    }

    static void Rights(int fade) {
        DrawTitleTree([&](ui::node::Control &parent) {
            AddTitleSprite(parent, TexManager.GetTexture("start", -1), CRect_i_(64, static_cast<int>(362), 512, 64), CRect_i_(0, 64, 512, 64), static_cast<u_char>(fade));
        });
    }

    static void Start(int fade) {
        DrawTitleTree([&](ui::node::Control &parent) {
            AddTitleSprite(parent, TexManager.GetTexture("start", -1), CRect_i_(64, static_cast<int>(296), 512, 64), CRect_i_(0, 0, 512, 64), static_cast<u_char>(fade));
        });
    }

    static void Attract(int TitleFade) {
        DrawTitleTree([&](ui::node::Control &parent) {
            AddTitleSprite(parent, TexManager.GetTexture("dc01", -1), CRect<int>(0, 80, 288, 160), CRect<int>(0, 0, 288, 160), 128);
            AddTitleSprite(parent, TexManager.GetTexture("dc01", -1), CRect<int>(288, 129, 352, 160), CRect<int>(288, 49, 352, 160), 128);
            AddTitleSprite(parent, TexManager.GetTexture("dc01", -1), CRect<int>(0, 366, 640, 48), CRect<int>(0, 208, 640, 48), TitleFade);
        });
    }

    static void AttractStart(int fade) {
        DrawTitleTree([&](ui::node::Control &parent) {
            AddTitleSprite(parent, TexManager.GetTexture("start2", -1), CRect<int>(192, 392, 256, 32), CRect<int>(0, 0, 256, 32), fade);
        });
    }

    static void Book(int fade_a1, int fade_a2, int fade_b1, int fade_b2, int fade_b3, bool first_caption) {
        DrawTitleTree([&](ui::node::Control &parent) {
            AddTitleSprite(parent, TexManager.GetTexture("0519", -1), CRect<int>(0, 0, 640, SCREEN_HEIGHT), CRect<int>(0, 0, 640, 448), 128);
            AddTitleSprite(parent, TexManager.GetTexture("0519p", -1), CRect<int>(540, 254, 88, 128), CRect<int>(89, 206, 88, 119), static_cast<u_char>(fade_a1));
            AddTitleSprite(parent, TexManager.GetTexture("0519p", -1), CRect<int>(540, 254, 88, 128), CRect<int>(0, 206, 88, 119), static_cast<u_char>(fade_a2));
            AddTitleSprite(parent, TexManager.GetTexture("0519p", -1), CRect<int>(450, 27, 105, 113), CRect<int>(117, 448, 105, 105), static_cast<u_char>(fade_b1));
            AddTitleSprite(parent, TexManager.GetTexture("0519p", -1), CRect<int>(450, 27, 105, 113), CRect<int>(222, 448, 105, 105), static_cast<u_char>(fade_b2));
            AddTitleSprite(parent, TexManager.GetTexture("0519p", -1), CRect<int>(450, 27, 105, 113), CRect<int>(327, 448, 105, 105), static_cast<u_char>(fade_b3));
            AddTitleSprite(parent, TexManager.GetTexture("0519p", -1), CRect<int>(350, 139, 208, 62), CRect<int>(432, 448, 208, 58), static_cast<u_char>(fade_b1));
            AddTitleSprite(parent, TexManager.GetTexture("0519p", -1), CRect<int>(350, 139, 208, 62), CRect<int>(432, 506, 208, 58), static_cast<u_char>(fade_b2));
            AddTitleSprite(parent, TexManager.GetTexture("0519p", -1), CRect<int>(350, 139, 208, 62), CRect<int>(432, 564, 208, 58), static_cast<u_char>(fade_b3));
            AddTitleSprite(parent, TexManager.GetTexture("0519p", -1), CRect<int>(100, 188, 117, 60), CRect<int>(0, 325, 117, 56), static_cast<u_char>(fade_a1));
            AddTitleSprite(parent, TexManager.GetTexture("0519p", -1), CRect<int>(100, 188, 117, 60), CRect<int>(0, 381, 117, 56), static_cast<u_char>(fade_a2));
        });
        if (first_caption) {
            DrawTitleTree([&](ui::node::Control &parent) {
                AddTitleSprite(parent, TexManager.GetTexture("0519p", -1), CRect<int>(6, 245, 178, 191), CRect<int>(388, 0, 178, 178), static_cast<u_char>(fade_a1));
                AddTitleSprite(parent, TexManager.GetTexture("0519p", -1), CRect<int>(184, 245, 178, 191), CRect<int>(388, 0, 178, 178), static_cast<u_char>(fade_a1));
                AddTitleSprite(parent, TexManager.GetTexture("0519p", -1), CRect<int>(362, 245, 178, 191), CRect<int>(388, 0, 178, 178), static_cast<u_char>(fade_a1));
                AddTitleSprite(parent, TexManager.GetTexture("0519p", -1), CRect<int>(6, 245, 178, 191), CRect<int>(210, 0, 178, 178), static_cast<u_char>(fade_a2));
                AddTitleSprite(parent, TexManager.GetTexture("0519p", -1), CRect<int>(184, 245, 178, 191), CRect<int>(210, 0, 178, 178), static_cast<u_char>(fade_a2));
                AddTitleSprite(parent, TexManager.GetTexture("0519p", -1), CRect<int>(362, 245, 178, 191), CRect<int>(210, 0, 178, 178), static_cast<u_char>(fade_a2));
            });
        }
    }

    static void Words(int fade_a1) {
        DrawTitleTree([&](ui::node::Control &parent) {
            AddTitleSprite(parent, TexManager.GetTexture("0519p", -1), CRect<int>(40, 193, 463, 221), CRect<int>(177, 206, 463, 242), static_cast<u_char>(fade_a1));
        });
    }
};

// The menu ring's icons and the manual's pages as they were drawn before their documents, word for word.
struct RetailMenuPieces {
    static void DrawMainMenuIcon(int x, int y, int icon, int selected, int bright, int alpha) {
        if (StayTex == nullptr) {
            StayTex = TexManager.GetTexture(const_cast<char *>("stayframe"), -1);
            if (StayTex == nullptr) {
                return;
            }
        }
        MENU_ICON_INFO *info = GetMenuIconInfo(icon);
        if (info == nullptr) {
            return;
        }

        static constexpr std::array<std::array<s16, 2>, 2> kFrameSize = {
            {{0x30, 0x20}, {0x3A, 0x28}}
        };

        int u = info->u;
        int v = info->v;
        int width = kFrameSize[selected][0];
        int height = kFrameSize[selected][1];
        if (selected) {
            u = info->selected_u;
            v = info->selected_v;
            if (icon == info->id) {
                width = 0x38;
            }
        }
        DrawMenuTree([&](ui::node::Control &parent) {
            AddMenuSpritePlain(parent, StayTex, CRect_i_(x, y, width, height - 1), CRect_i_(u, v, width, height), alpha).modulate = MenuGrey(bright, alpha);
        });

        if (selected) {
            x += 0x44;
            y += 1;
        } else {
            x += 0x40;
            y -= 1;
        }
        auto painted = [&](CTexture *texture) {
            DrawMenuTree([&](ui::node::Control &parent) {
                AddMenuSpritePlain(parent, texture, CRect_i_(x, y, info->label_width, info->label_height - 1),
                                   CRect_i_(info->label_u, info->label_v, info->label_width, info->label_height), alpha)
                    .modulate = MenuGrey(bright, alpha);
            });
        };
        if (text::caption::Ready()) {
            text::textwipe::Both([&](bool runtime) {
                if (!runtime || !text::caption::Draw(icon, x, y, info->label_width, alpha, bright)) {
                    painted(StayTex);
                }
            });
            return;
        }
        painted(StayTex);
    }

    static void DrawPrevNextCursor() {
        CTexture *texture = TexManager.GetTexture("mncursor", -1);

        if (texture == nullptr) {
            return;
        }

        CRect_i_                     texel(0x40, 0, 0x20, 0x20);
        constexpr std::array<int, 2> x = {0x40, 0x222};
        int                          image_count = GetNowManualPartTgaNum();

        DrawMenuTree([&](ui::node::Control &parent) {
            for (int cursor = 0; cursor < 2; cursor++, texel.y += 0x20) {
                if (cursor == 0 && ManualMenu.image_page == 0) {
                    continue;
                }

                if (cursor == 1 && ManualMenu.image_page == image_count - 1) {
                    return;
                }

                CRect_i_ screen(x[cursor], 0x106, texel.width, texel.height);
                AddMenuSprite(parent, texture, screen, texel);
            }
        });
    }

    static void Pages() {
        bool tree_after = false;
        {
            ScopedMenuTree           tree;
            ui::node::Control       &parent = tree.Parent();
            const int  image_count = std::clamp(GetNowManualPartTgaNum(), 0, static_cast<int>(std::size(ManualMenuTex)));
            const int  target = -(ManualMenu.image_page * 0x280);
            const auto distance = static_cast<float>(target - ManualMenu.image_offset);
            ManualMenu.image_offset += static_cast<int>(distance / 4.0f);
            if (std::abs(static_cast<int>(distance)) <= 3) {
                ManualMenu.image_offset = target;
            }

            int x = ManualMenu.image_offset;
            for (int image = 0; image < image_count; image++, x += 0x280) {
                if (x > 0x280) {
                    break;
                }

                int source_x = 0;
                int screen_x = x;
                int width = 0x280;
                MenuTextureClip(screen_x, source_x, width, 0, 0x280);
                width = std::clamp(width, 0, 0x280);

                CRect_i_  screen(screen_x, 0, width, SCREEN_HEIGHT);
                CRect_i_  texel(source_x, 0, width, 0x1C0);
                CTexture *texture = ManualMenuTex[image];
                if (texture != nullptr) {
                    AddMenuSpriteColoured(parent, texture, screen, texel, 100, 100, 100, 0x80);
                } else {
                    int previous = image - 1;
                    while (previous >= 0 && ManualMenuTex[previous] == nullptr) {
                        --previous;
                    }
                    if (previous >= 0) {
                        AddMenuSpriteColoured(parent, ManualMenuTex[previous], screen, texel, 0x50, 0x50, 0x50, 0x80);
                    }
                }
            }
            tree_after = true;
        }
        if (tree_after) {
            DrawPrevNextCursor();
        }
    }
};

// A message's speech bubble and the marks over its text as they were drawn before their documents, word for word, for a message `mes`.
struct RetailMessage {
    inline static const ClsMes *g_choice_mes = nullptr;
    inline static int           g_choice_first_row = 0;
    inline static bool          g_choice_more_above = false;
    inline static bool          g_choice_more_below = false;

    static void AddMenuDraw(ui::node::Control &, const std::function<void()> &) {}

    static void SetspRGBA(spRGBA *colour, int r, int g, int b, int a) {
        colour->r = r;
        colour->g = g;
        colour->b = b;
        colour->a = a;
    }

    static void AddMesWin_sub(const ClsMes *mes, ui::node::Control &parent, CTexture *texture, int dx, int dy, int frame) {
        int area[4];
        int pos[2];

        area[0] = mes->win_x;
        area[1] = mes->win_y;
        area[2] = mes->win_x + mes->win_width;
        area[3] = mes->win_y + mes->win_height;
        pos[0] = mes->grow_x;
        pos[1] = mes->grow_y;
        AreaAddPos(area, pos, area);

        if (mes->tail_on != 0) {
            pos[0] = mes->tail_tip_x;
            pos[1] = mes->tail_tip_y;
            AreaAddPos(area, pos, area);
            pos[0] = mes->tail_left_x;
            pos[1] = mes->tail_left_y;
            AreaAddPos(area, pos, area);
            pos[0] = mes->tail_right_x;
            pos[1] = mes->tail_right_y;
            AreaAddPos(area, pos, area);

            if (mes->fukidashi_shape == 2) {
                pos[0] = mes->tail_tip_x - 5;
                pos[1] = mes->tail_tip_y - 5;
                AreaAddPos(area, pos, area);
                pos[0] = mes->tail_tip_x + 5;
                pos[1] = mes->tail_tip_y + 5;
                AreaAddPos(area, pos, area);
            }
        }

        int left = area[0];
        int top = area[1];
        int right = area[2];
        int bottom = area[3];
        int draw_width = right - left;
        int height = bottom - top;
        int tex_x = static_cast<int>(LinerInterpolation(mes->grow_x, left, mes->fade));
        int tex_y = static_cast<int>(LinerInterpolation(mes->grow_y, top, mes->fade));
        draw_width = static_cast<int>(draw_width * mes->fade);
        int draw_height = static_cast<int>(height * mes->fade);
        int screen_y = tex_y;
        tex_y -= top;
        int screen_x = tex_x + dx;
        screen_y += dy;

        if (frame != 0) {
            spRGBA bright;
            spRGBA dim;

            SetspRGBA(&bright, 0x80, 0x80, 0x80, 0x80);
            SetspRGBA(&dim, 0x60, 0x60, 0x60, 0x80);

            // A piece shaded between the bright middle and the dim edge, its triangles meeting along the diagonal retail's strip gave it. One of
            // negative size (a growing bubble's truncated edges can come out a pixel short) goes to retail's call, which draws it mirrored.
            const auto piece = [&](const CRect_i_ &dest, const CRect_i_ &source, const spRGBA &top_left, const spRGBA &top_right, const spRGBA &bottom_left,
                                   const spRGBA &bottom_right, int mode) {
                if (dest.width < 0 || dest.height < 0) {
                    AddMenuDraw(parent, [texture, dest, source, colours = std::array<spRGBA, 4>{top_left, top_right, bottom_left, bottom_right}, mode]() mutable {
                        set2DSprite(GetVif1Packet(), texture, dest, source, &colours[0], &colours[1], &colours[2], &colours[3], mode);
                    });
                    return;
                }
                AddMenuSprite(parent, texture, dest, source).shade =
                    ui::node::Corners{MenuColour(top_left), MenuColour(top_right), MenuColour(bottom_left), MenuColour(bottom_right),
                                      mode != 0 ? ui::node::Diagonal::Rising : ui::node::Diagonal::Falling};
            };

            if (MesAbsDrawOff == 0) {
                piece(CRect_i_(screen_x, screen_y, draw_width, draw_height), CRect_i_(tex_x, tex_y, draw_width, draw_height), dim, dim, dim, dim, 1);
            }

            float win_left = mes->win_x;
            float win_top = mes->win_y;
            float win_w = mes->win_width;
            float win_h = mes->win_height;

            int outer_x = static_cast<int>(LinerInterpolation(mes->grow_x, win_left, mes->fade));
            int outer_y = static_cast<int>(LinerInterpolation(mes->grow_y, win_top, mes->fade));
            int outer_w = static_cast<int>(win_w * mes->fade);
            int outer_h = static_cast<int>(win_h * mes->fade);

            float core_left = mes->win_x + mes->win_width / 6.0f;
            float core_top = mes->win_y + mes->win_height / 6.0f;
            float core_width = 2.0f * mes->win_width / 3.0f;
            float core_height = 2.0f * mes->win_height / 3.0f;

            int core_x = static_cast<int>(LinerInterpolation(mes->grow_x, core_left, mes->fade));
            int core_y = static_cast<int>(LinerInterpolation(mes->grow_y, core_top, mes->fade));
            int core_w = static_cast<int>(core_width * mes->fade);
            int core_h = static_cast<int>(core_height * mes->fade);

            int right_x = core_x + core_w;
            int upper_screen_y = outer_y;
            int core_screen_y = core_y;
            int lower_screen_y = core_y + core_h;
            int left_w = core_x - outer_x;
            int right_w = outer_x + outer_w - core_x - core_w;
            int upper_h = core_y - outer_y;
            int lower_h = outer_y + outer_h - core_y - core_h;
            outer_y -= top;
            core_y -= top;
            int middle_screen_y = core_screen_y;
            int lower_tex_y = core_y + core_h;
            int upper_tex_h = core_y - outer_y;
            int lower_tex_h = outer_y + outer_h - core_y - core_h;

            if (MesAbsDrawOff == 0) {
                piece(CRect_i_(outer_x, upper_screen_y, left_w, upper_h), CRect_i_(outer_x, outer_y, left_w, upper_tex_h), dim, dim, dim, bright, 1);
                piece(CRect_i_(core_x, upper_screen_y, core_w, upper_h), CRect_i_(core_x, outer_y, core_w, upper_tex_h), dim, dim, bright, bright, 1);
                piece(CRect_i_(right_x, upper_screen_y, right_w, upper_h), CRect_i_(right_x, outer_y, right_w, upper_tex_h), dim, dim, bright, dim, 0);
                piece(CRect_i_(outer_x, middle_screen_y, left_w, core_h), CRect_i_(outer_x, core_y, left_w, core_h), dim, bright, dim, bright, 1);
                piece(CRect_i_(core_x, middle_screen_y, core_w, core_h), CRect_i_(core_x, core_y, core_w, core_h), bright, bright, bright, bright, 1);
                piece(CRect_i_(right_x, middle_screen_y, right_w, core_h), CRect_i_(right_x, core_y, right_w, core_h), bright, dim, bright, dim, 1);
                piece(CRect_i_(outer_x, lower_screen_y, left_w, lower_h), CRect_i_(outer_x, lower_tex_y, left_w, lower_tex_h), dim, bright, dim, dim, 0);
                piece(CRect_i_(core_x, lower_screen_y, core_w, lower_h), CRect_i_(core_x, lower_tex_y, core_w, lower_tex_h), bright, bright, dim, dim, 1);
                piece(CRect_i_(right_x, lower_screen_y, right_w, lower_h), CRect_i_(right_x, lower_tex_y, right_w, lower_tex_h), bright, dim, dim, dim, 1);
            }
        } else if (MesAbsDrawOff == 0) {
            AddMenuSpritePlain(parent, texture, CRect_i_(screen_x, screen_y, draw_width, draw_height), CRect_i_(tex_x, tex_y, draw_width, draw_height),
                               std::min(mes->edge_alpha, 0x80))
                .modulate = MenuGrey(0, std::min(mes->edge_alpha, 0x80));
        }
    }

    static void Marks(ClsMes *mes, int offset_x, int offset_y) {
        CTexture *texture = nullptr;
        DrawMenuTree([&](ui::node::Control &parent) {
            if (mes->page_arrow != 0 &&
                ((mes->text_no >= mes->text_len && mes->cursor_row < 0) || mes->waiting != 0) &&
                (mes->blink >> 4) % 2 != 0) {
                texture = TexManager.GetTexture("syst04", -1);

                int screen_x = mes->text_x + (mes->char_width * mes->text_columns >> 1) - 8;
                int screen_y = mes->text_y + mes->char_height * mes->text_rows;

                CRect_i_ screen(screen_x + offset_x, screen_y + offset_y, 0x10, 0x10);
                CRect_i_ texel(0, 0, 0x10, 0x10);

                if (MesAbsDrawOff == 0) {
                    AddMenuSpritePlain(parent, texture, screen, texel, std::min(mes->edge_alpha, 0x80));
                }
            }

            if (mes->end_mark != 0) {
                texture = TexManager.GetTexture("syst04", -1);

                int screen_x = mes->text_x + (mes->char_width * mes->text_columns >> 1) - 8;
                int screen_y = mes->text_y + mes->char_height * mes->text_rows;

                CRect_i_ screen(screen_x + offset_x, screen_y + offset_y, 0x10, 0x10);
                CRect_i_ texel(0, 0, 0x10, 0x10);

                if (MesAbsDrawOff == 0) {
                    AddMenuSpritePlain(parent, texture, screen, texel, std::min(mes->edge_alpha, 0x80));
                }
            }

            // The dialog framework's choice window, its choices running on past it: the page arrow, blinking as
            // it does, where the page arrow goes for more below, and turned over above the first choice for
            // more above (ClsMesSetChoiceScroll).
            if (mes == g_choice_mes && mes->cursor_row >= 0 && (g_choice_more_above || g_choice_more_below) &&
                (mes->blink >> 4) % 2 != 0 && MesAbsDrawOff == 0) {
                texture = TexManager.GetTexture("syst04", -1);

                int       screen_x = mes->text_x + (mes->char_width * mes->text_columns >> 1) - 8 + offset_x;
                const int alpha = std::min(mes->edge_alpha, 0x80);

                if (g_choice_more_above) {
                    int screen_y = mes->text_y + mes->char_height * g_choice_first_row - 0x10;
                    AddMenuSpritePlain(parent, texture, CRect_i_(screen_x, screen_y + offset_y, 0x10, 0x10), CRect_i_(0, 0, 0x10, 0x10), alpha).flip_v = true;
                }

                if (g_choice_more_below) {
                    int screen_y = mes->text_y + mes->char_height * mes->text_rows;
                    AddMenuSpritePlain(parent, texture, CRect_i_(screen_x, screen_y + offset_y, 0x10, 0x10), CRect_i_(0, 0, 0x10, 0x10), alpha);
                }
            }

            if (mes->cursor_row >= 0) {
                texture = TexManager.GetTexture("gaiji", -1);

                // The cursor stands two characters further left, clear of the choice text.
                int screen_x = mes->text_x;
                screen_x -= 0xC;
                screen_x -= mes->char_width * 2;

                mes->cursor_y = (mes->cursor_y + mes->char_height * mes->cursor_row) / 2;

                int screen_y = mes->cursor_y + mes->text_y;

                CRect_i_ screen(screen_x + offset_x, screen_y - 4 + offset_y, 0x20, 0x20);
                CRect_i_ texel(0x60, 0x60, 0x20, 0x20);

                // The dialog framework's window: the hand is at the mouse pointer while one is in use.
                float pointer_x = 0.0f;
                float pointer_y = 0.0f;
                if (mes == g_choice_mes && MenuPointerHand(pointer_x, pointer_y)) {
                    screen = CRect_i_(static_cast<int>(pointer_x), static_cast<int>(pointer_y), 0x20, 0x20);
                }

                if (MesAbsDrawOff == 0) {
                    AddMenuSpritePlain(parent, texture, screen, texel, std::min(mes->edge_alpha, 0x80));
                }
            } else {
                mes->cursor_y = 0;
            }
        });
    }
};

// The event battle's buttons and what a press shows as they were drawn before their document, word for word.
struct RetailEventBattle {
    inline static CTexture *tex = nullptr;
    inline static CTexture *tex2 = nullptr;
    inline static int       ok_draw_cnt = 0;
    inline static int       ok_type = 0;
    inline static CRect_i_  OkRect[7];
    inline static CRect_i_  CoolRect[7];

    static void AddButton(ui::node::Control &parent, int buttons, int x, int y, float scale, int early) {
        if (x < -0x20) {
            return;
        }

        if (x > 0x280) {
            return;
        }

        if (early != 0) {
            AddButtonSub(parent, x, y, 0, 0x60, scale);
        } else if ((buttons & 0x20) != 0) {
            AddButtonSub(parent, x, y, 0, 0, scale);
        } else if ((buttons & 0x10) != 0) {
            AddButtonSub(parent, x, y, 0x20, 0, scale);
        } else if ((buttons & 0x80) != 0) {
            AddButtonSub(parent, x, y, 0x40, 0, scale);
        } else if ((buttons & 0x40) != 0) {
            AddButtonSub(parent, x, y, 0x60, 0, scale);
        } else if ((buttons & 0x1000) != 0) {
            if ((buttons & 0x8000) != 0) {
                AddButtonSub(parent, x, y, 0x20, 0x40, scale);
            } else if ((buttons & 0x2000) != 0) {
                AddButtonSub(parent, x, y, 0, 0x40, scale);
            } else {
                AddButtonSub(parent, x, y, 0, 0x20, scale);
            }
        } else if ((buttons & 0x8000) != 0) {
            AddButtonSub(parent, x, y, 0x60, 0x20, scale);
        } else if ((buttons & 0x2000) != 0) {
            AddButtonSub(parent, x, y, 0x40, 0x20, scale);
        } else if ((buttons & 0x4000) != 0) {
            if ((buttons & 0x8000) != 0) {
                AddButtonSub(parent, x, y, 0x60, 0x40, scale);
            } else if ((buttons & 0x2000) != 0) {
                AddButtonSub(parent, x, y, 0x40, 0x40, scale);
            } else {
                AddButtonSub(parent, x, y, 0x20, 0x20, scale);
                return;
            }
        }
    }

    static void AddButtonSub(ui::node::Control &parent, int x, int y, int texture_x, int texture_y, float scale) {
        auto     width = static_cast<int>(32.0f * scale);
        auto     height = static_cast<int>(32.0f * scale);
        CRect_i_ screen;
        CRect_i_ texel;

        // The prompt grows about its own centre.
        x -= (width - 32) >> 1;
        y -= (height - 32) >> 1;
        texel.x = texture_x;
        texel.y = texture_y;
        texel.width = 32;
        texel.height = 32;
        screen.x = x;
        screen.y = y;
        screen.width = width;
        screen.height = height;
        AddMenuSpritePlain(parent, tex, screen, texel, 0x80);
    }

    static void AddDrawOk(ui::node::Control &parent, int x) {
        // clang-format off
        static sceVu0FVECTOR dir[8] = {
            {1.0f, 0.0f, 0.0f, 0.0f},   {-1.0f, 0.0f, 0.0f, 0.0f},
            {0.0f, 1.0f, 0.0f, 0.0f},   {0.0f, -1.0f, 0.0f, 0.0f},
            {1.0f, 1.0f, 0.0f, 0.0f},   {1.0f, -1.0f, 0.0f, 0.0f},
            {-1.0f, 1.0f, 0.0f, 0.0f},  {-1.0f, -1.0f, 0.0f, 0.0f},
        };
        // clang-format on

        if (ok_draw_cnt <= 0) {
            return;
        }

        CRect_i_ success_texel(0, 0xD0, 0x1A, 0x10);
        CRect_i_ cool_texel(0, 0xE0, 0x32, 0x10);
        int      lang = LanguageCode;

        if (lang < LANG_JAPANESE || lang >= LANG_COUNT) {
            lang = LANG_ENGLISH_US;
        }

        success_texel = OkRect[lang];
        cool_texel = CoolRect[lang];
        CRect_i_      spark_texel(0x20, 0x60, 0x20, 0x20);
        sceVu0FVECTOR offset;
        CRect_i_     *texel = &success_texel;

        if (ok_type != 0) {
            texel = &cool_texel;
        }

        if ((ok_draw_cnt / 3) % 2 != 0) {
            int      width = texel->width;
            int      left = 200 - (width >> 1);
            int      height = texel->height;
            int      top = 318 - height;
            CRect_i_ result_screen(left, top, width, height);

            AddMenuSpritePlain(parent, tex2, result_screen, CRect_i_(texel->x, texel->y, result_screen.width, result_screen.height), 0x80);
        }

        texel = &spark_texel;
        int spark_x = x + 0x18;

        for (auto &direction : dir) {
            sceVu0Normalize(direction, direction);
            sceVu0ScaleVector(offset, direction, 2.0f * static_cast<float>(30 - ok_draw_cnt));
            int width = texel->width;
            int half = width >> 1;
            int left = spark_x + static_cast<int>(offset[0]) - half;
            int bottom = static_cast<int>(offset[1]) + 0x160;
            int height = texel->height;
            int top = bottom - height - 2;
            int alpha = 0x80 - static_cast<int>(static_cast<float>(30 - ok_draw_cnt * 2) * 128.0 / 30.0);

            if (alpha > 0) {
                CRect_i_ screen(left, top, width, height);
                AddMenuSpritePlain(parent, tex, screen, spark_texel, static_cast<unsigned char>(alpha));
            }
        }
    }
};

// The town's HUD, the Georama's gauge, an event's picture and the analysis page as they were drawn before their documents, word for word.
struct RetailTown {
    class CRectZero : public CRect_i_ {
    public:
        CRectZero() {
            height = 0;
            width = 0;
            y = 0;
            x = 0;
        }

        CRectZero(s32 x, s32 y, s32 width, s32 height) {
            this->x = x;
            this->y = y;
            this->width = width;
            this->height = height;
        }
    };

    static void DrawDay() {
        if (draw_day_flag != 0) {
            int       week = 0;
            int       x = 0;
            int       width = 0;
            int       alpha = 0;
            int       day = 0;
            int       digit[4];
            CTexture *texture = nullptr;
            int       count = 0;
            int       drawn = 0;
            int       remain = 0;
            int       value = 0;

            draw_day_cnt -= 0.02f;

            if (draw_day_cnt < 0.0f) {
                draw_day_cnt = 0.0f;
                draw_day_flag = 0;
            }

            day = SaveData->GetDay() + 1;
            week = EdGetTime(NowTime);
            week++;

            if (week > 3) {
                week = 0;
            }

            x = 0x140;

            if (draw_day_cnt > 4.0f) {
                alpha = static_cast<int>(128.0f * (5.0f - draw_day_cnt));
            } else if (draw_day_cnt > 1.0f) {
                alpha = 0x80;
            } else {
                alpha = static_cast<int>(128.0f * draw_day_cnt);
            }

            count = 1;
            digit[3] = day / 1000;
            digit[2] = day % 1000 / 100;
            digit[1] = day % 100 / 10;
            digit[0] = day % 10;
            width = 0xA8;

            if (day >= 10) {
                width += 0x18;
                count++;
            }

            if (day >= 100) {
                width += 0x18;
                count++;
            }

            if (day >= 1000) {
                width += 0x18;
                count++;
            }

            x -= width >> 1;
            setbilinear(0);
            texture = TexManager.GetTexture("whatsday", -1);

            CRect_i_  title(0x30, 0x58, 0x30, 0x18);
            CRect_i_  nichi(0x64, 0x40, 0x10, 0x18);
            CRect_i_  weekday(0, 0x40, 0x18, 0x18);
            CRect_i_  dai(0, 0x58, 0x30, 0x18);
            CRect_i_  bar_left(0, 0x70, 0x10, 0x10);
            CRect_i_  bar_middle(0x10, 0x70, 0x10, 0x10);
            CRect_i_  bar_right(0x20, 0x70, 0x10, 0x10);
            CRect_i_  word(0x78, 0x62, 0x65, 0x20);
            CRect_i_  word_end(0xDD, 0x62, 0x22, 0x20);
            CRectZero week_name[4];

            switch (LanguageCode) {
                case LANG_ENGLISH_US:
                case LANG_ENGLISH_UK:
                    week_name[0].x = 0x78;
                    week_name[0].y = 2;
                    week_name[0].width = 0x50;
                    week_name[0].height = 0x20;
                    week_name[1].x = 0x78;
                    week_name[1].y = 0x22;
                    week_name[1].width = 0x68;
                    week_name[1].height = 0x20;
                    week_name[2].x = 0x78;
                    week_name[2].y = 0x42;
                    week_name[2].width = 0x38;
                    week_name[2].height = 0x20;
                    week_name[3].x = 0xC8;
                    week_name[3].y = 0x42;
                    week_name[3].width = 0x38;
                    week_name[3].height = 0x20;
                    break;
                case LANG_GERMAN:
                    word.x = 0x78;
                    word.y = 0x62;
                    word.width = 0x88;
                    word.height = 0x20;
                    word_end.x = 0;
                    word_end.y = 0;
                    word_end.width = 0;
                    word_end.height = 0;
                    week_name[0].x = 0x78;
                    week_name[0].y = 2;
                    week_name[0].width = 0x50;
                    week_name[0].height = 0x20;
                    week_name[1].x = 0x78;
                    week_name[1].y = 0x22;
                    week_name[1].width = 0x76;
                    week_name[1].height = 0x20;
                    week_name[2].x = 0x78;
                    week_name[2].y = 0x42;
                    week_name[2].width = 0x46;
                    week_name[2].height = 0x20;
                    week_name[3].x = 0xC4;
                    week_name[3].y = 0x42;
                    week_name[3].width = 0x40;
                    week_name[3].height = 0x20;
                    break;
                case LANG_SPANISH:
                    word.x = 0x78;
                    word.y = 0x62;
                    word.width = 0x88;
                    word.height = 0x20;
                    word_end.x = 0;
                    word_end.y = 0;
                    word_end.width = 0;
                    word_end.height = 0;
                    week_name[0].x = 0x78;
                    week_name[0].y = 2;
                    week_name[0].width = 0x50;
                    week_name[0].height = 0x20;
                    week_name[1].x = 0x78;
                    week_name[1].y = 0x22;
                    week_name[1].width = 0x3E;
                    week_name[1].height = 0x20;
                    week_name[2].x = 0x78;
                    week_name[2].y = 0x42;
                    week_name[2].width = 0x46;
                    week_name[2].height = 0x20;
                    week_name[3].x = 0x78;
                    week_name[3].y = 0x42;
                    week_name[3].width = 0x46;
                    week_name[3].height = 0x20;
                    break;
                case LANG_FRENCH:
                    word.x = 0x78;
                    word.y = 0x62;
                    word.width = 0x60;
                    word.height = 0x20;
                    word_end.x = 0;
                    word_end.y = 0;
                    word_end.width = 0;
                    word_end.height = 0;
                    week_name[0].x = 0x78;
                    week_name[0].y = 2;
                    week_name[0].width = 0x40;
                    week_name[0].height = 0x20;
                    week_name[1].x = 0x78;
                    week_name[1].y = 0x22;
                    week_name[1].width = 0x8C;
                    week_name[1].height = 0x20;
                    week_name[2].x = 0x78;
                    week_name[2].y = 0x42;
                    week_name[2].width = 0x32;
                    week_name[2].height = 0x20;
                    week_name[3].x = 0xAA;
                    week_name[3].y = 0x42;
                    week_name[3].width = 0x34;
                    week_name[3].height = 0x20;
                    break;
                case LANG_ITALIAN:
                    word.x = 0x78;
                    word.y = 0x62;
                    word.width = 0x44;
                    word.height = 0x20;
                    word_end.x = 0;
                    word_end.y = 0;
                    word_end.width = 0;
                    word_end.height = 0;
                    week_name[0].x = 0x78;
                    week_name[0].y = 2;
                    week_name[0].width = 0x50;
                    week_name[0].height = 0x20;
                    week_name[1].x = 0x78;
                    week_name[1].y = 0x22;
                    week_name[1].width = 0x76;
                    week_name[1].height = 0x20;
                    week_name[2].x = 0x76;
                    week_name[2].y = 0x42;
                    week_name[2].width = 0x32;
                    week_name[2].height = 0x20;
                    week_name[3].x = 0xA4;
                    week_name[3].y = 0x42;
                    week_name[3].width = 0x38;
                    week_name[3].height = 0x20;
                    break;
            }

            CRectZero week_word;
            week_word = week_name[week];
            CRectZero cell(0, 0, 0x18, 0x20);
            CRectZero number;

            if (texture != nullptr) {
                ui::node::Root     root;
                ui::node::Control &parent = root.Content();
                // Sampled as the switch left it: the clock before sets it, but isn't drawn while fishing or with time stopped.
                parent.texture_filter = RetailFilter();

                switch (LanguageCode) {
                    case LANG_JAPANESE:
                        AddMenuSpritePlain(parent, texture, CRect_i_(x, 0xE4, title.width, title.height), title, alpha);
                        x += 0x30;
                        break;
                    case LANG_ENGLISH_US:
                    case LANG_ENGLISH_UK:
                        width = week_word.width + (word_end.width + (word.width + ((count - 1) * 32)) + 0x48);
                        x = 0x140 - (width >> 1);
                        AddMenuSpritePlain(parent, texture, CRect_i_(x, 0xE4, word.width, word.height), word, alpha);
                        x += word.width + 0xC;
                        AddMenuSpritePlain(parent, texture, CRect_i_(x, 0xE4, word_end.width, word_end.height), word_end, alpha);
                        x += word_end.width + 0xC;
                        break;
                    case LANG_FRENCH:
                    case LANG_GERMAN:
                    case LANG_ITALIAN:
                    case LANG_SPANISH:
                        width = week_word.width + (word_end.width + (word.width + ((count - 1) * 32)) + 0x38);
                        x = 0x140 - (width >> 1);
                        AddMenuSpritePlain(parent, texture, CRect_i_(x, 0xE4, word.width, word.height), word, alpha);
                        x += word.width + 0xC;
                        break;
                }

                for (int n = count; n > 0; n--) {
                    number = cell;
                    value = digit[n - 1];

                    number.x += number.width * (value % 5);
                    number.y += number.height * (value / 5);
                    AddMenuSpritePlain(parent, texture, CRect_i_(x, 0xE2, number.width, number.height), number, alpha);
                    x += number.width;
                }

                switch (LanguageCode) {
                    case LANG_JAPANESE:
                        AddMenuSpritePlain(parent, texture, CRect_i_(x, 0xE4, dai.width, dai.height), dai, alpha);
                        x += dai.width;
                        AddMenuSpritePlain(parent, texture, CRect_i_(x, 0xE4, nichi.width, nichi.height), nichi, alpha);
                        x += nichi.width;
                        weekday.x += week * 0x18;
                        AddMenuSpritePlain(parent, texture, CRect_i_(x, 0xE4, weekday.width, weekday.height), weekday, alpha);
                        break;
                    case LANG_ENGLISH_US:
                    case LANG_ENGLISH_UK:
                    case LANG_FRENCH:
                    case LANG_GERMAN:
                    case LANG_ITALIAN:
                    case LANG_SPANISH:
                        AddMenuSpritePlain(parent, texture, CRect_i_(x, 0xE4, nichi.width, nichi.height), nichi, alpha);
                        x += nichi.width;
                        AddMenuSpritePlain(parent, texture, CRect_i_(x, 0xE4, week_word.width, week_word.height), week_word, alpha);
                        break;
                }

                drawn = 0;
                x = 0x134 - (width >> 1);
                AddMenuSpritePlain(parent, texture, CRect_i_(x, 0xFC, bar_left.width, bar_left.height), bar_left, alpha);
                drawn += bar_left.width;
                x += bar_left.width;
                remain = width - (bar_right.width >> 2);

                while (drawn < width - bar_right.width) {
                    AddMenuSpritePlain(parent, texture, CRect_i_(x, 0xFC, bar_middle.width, bar_middle.height), bar_middle, alpha);
                    x += bar_middle.width;
                    remain -= bar_middle.width;
                    drawn += bar_middle.width;
                }

                bar_right.x += bar_right.width - remain;
                bar_right.width = remain;
                AddMenuSpritePlain(parent, texture, CRect_i_(x, 0xFC, bar_right.width, bar_right.height), bar_right, alpha);

                root.Layout();
                root.Draw(*TreeCanvas());
            }
        }
    }

    static void PartStock(EDITPARTS_INFO *info) {
        int      stock = info->stock;
        int      percent = (stock - info->placed) * 100 / stock;
        CRect_i_ back;
        CRect_i_ bar;
        CRect_i_ fill;

        back.x = 0x1F20;
        back.y = 0xBF8;
        back.width = 0x680;
        back.height = 0x70;
        bar.x = 0x1F40;
        bar.y = 0xC08;
        bar.width = 0x640;
        bar.height = 0x50;
        fill.x = 0x1F40;
        fill.y = 0xC08;
        fill.width = percent * 0x10;
        fill.height = 0x50;
        DrawMenuTree([&](ui::node::Control &parent) {
            AddMenuBox(parent, back, 0x14, 0x14, 0x14, 0x80);
            AddMenuBox(parent, bar, 0x64, 0x64, 0x64, 0x80);
            AddMenuBox(parent, fill, 0xB4, 0x64, 0x28, 0x80);
            AddAtraBuildNum(parent, info, 0x1F4, 0x181, 0x80);
        });
    }

    static void EventPicture(ED_SPRITE *sprite, const CRect_i_ &screen, const CRect_i_ &texel, bool holds_frame_picture) {
        const ui::node::Color colour = {static_cast<float>(static_cast<u_char>(sprite->red)) / 128.0f, static_cast<float>(static_cast<u_char>(sprite->green)) / 128.0f,
                                        static_cast<float>(static_cast<u_char>(sprite->blue)) / 128.0f, MenuAlpha(static_cast<u_char>(sprite->alpha))};
        DrawMenuTree([&](ui::node::Control &parent) {
            // A picture a script gives no or a negative size, which retail's calls draw mirrored or stretched from one texel, goes to them.
            if (texel.width <= 0 || texel.height <= 0 || screen.width <= 0 || screen.height <= 0) {
                AddMenuDraw(parent, [sprite, screen, texel] {
                    if (sprite->rotated == 0) {
                        set2DSprite(GetVif1Packet(), &sprite->texture, screen, texel, static_cast<u_char>(sprite->red), static_cast<u_char>(sprite->green),
                                    static_cast<u_char>(sprite->blue), static_cast<u_char>(sprite->alpha));
                    } else {
                        set2DSpriteRot(GetVif1Packet(), &sprite->texture, screen, texel, sprite->rotation_x, sprite->rotation_y, sprite->rotation,
                                       static_cast<u_char>(sprite->red), static_cast<u_char>(sprite->green), static_cast<u_char>(sprite->blue),
                                       static_cast<u_char>(sprite->alpha));
                    }
                });
                return;
            }
            if (sprite->rotated == 0) {
                if (holds_frame_picture && screen.x <= 0 && screen.y <= 0 && screen.x + screen.width >= ui::metrics::kScreenWidth &&
                    screen.y + screen.height >= ui::metrics::kScreenHeight) {
                    AddMenuDraw(parent, [tex0 = sprite->texture.tex0, tex1 = sprite->bilinear != 0 ? 0x61ul : 0x41ul, screen, texel, red = sprite->red, green = sprite->green,
                                         blue = sprite->blue, alpha = sprite->alpha] {
                        ui::Picture::DrawSides(tex0, tex1, render::draw2d::SpriteState(), ui::Rect(screen.x, screen.y, screen.width, screen.height),
                                               ui::Rect(texel.x, texel.y, texel.width, texel.height), red, green, blue, alpha);
                    });
                }
                AddMenuSpritePlain(parent, &sprite->texture, screen, texel, 0x80).modulate = colour;
            } else {
                ui::node::TextureRect &picture = AddMenuSpritePlain(parent, &sprite->texture, screen, texel, 0x80);
                picture.modulate = colour;
                picture.turn = ui::node::Turn{.pivot = {static_cast<float>(sprite->rotation_x), static_cast<float>(sprite->rotation_y)},
                                              .angle = sprite->rotation,
                                              .call = ui::node::TurnCall::Event};
            }
        });
    }

    inline static CTexture *AnaBar = nullptr;
    inline static int       ButtonAdd = 0;

    static void AnalyzeBackDraw(int AnalyzeBackBlockCnt, int alpha, int brightness) {
        int x = (AnalyzeBackBlockCnt / 5) - 0x36;
        int y = 0x3C;

        DrawMenuTree([&](ui::node::Control &parent) {
            for (int column = 0; column < 0xD; column++, x += 0x36, y = 0x3C) {
                for (int row = 0; row < 5; row++, y += 0x36) {
                    int bottom = 0x36;
                    int top = 0;

                    if (y < 0x50) {
                        top = 0x50 - y;
                    }

                    if (y + 0x36 > 0x130) {
                        bottom = 0x130 - y;
                    }

                    AddMenuSpriteColoured(parent, AnaBar, CRect_i_(x, y + top, 0x36, bottom - top), CRect_i_(0x36, top, 0x36, bottom - top), brightness, brightness, brightness, alpha);
                }
            }
        });
    }

    static void AnalyzeLineGrowing(float bar) {
        DrawMenuTree([&](ui::node::Control &parent) {
            AddMenuSprite(parent, AnaBar, CRect_i_(0, 0x130, static_cast<int>(bar), 0x18), CRect_i_(0, 0x36, 0x20, 0x18));

            for (int x = 0x75; static_cast<float>(x) < bar; x += 0xB5) {
                auto segment_width = static_cast<int>(bar - static_cast<float>(x));

                if (segment_width > 0x3C) {
                    segment_width = 0x3C;
                }

                AddMenuSprite(parent, AnaBar, CRect_i_(x, 0x130, segment_width, 0xF), CRect_i_(0x20, 0x36, 0x36, 0xF));
            }
        });
    }

    static void AnalyzeLine(const std::array<float, 3> &AnalyzeFill) {
        DrawMenuTree([&](ui::node::Control &parent) {
            AddMenuSprite(parent, AnaBar, CRect_i_(0, 0x130, 0x280, 0x18), CRect_i_(0, 0x36, 0x20, 0x18));

            for (int bar = 0, x = 0x75; x < 0x280; bar++, x += 0xB5) {
                int width = 0x280 - x;

                if (width > 0x3C) {
                    width = 0x3C;
                }

                if (AnalyzeFill[bar] > 0.0f) {
                    AddMenuSprite(parent, AnaBar, CRect_i_(x, 0x130, width, 0xF), CRect_i_(0x20, 0x36, 0x36, 0xF));
                }
            }
        });
    }

    static void AnalyzeBars(std::array<float, 3> &AnalyzeFill, const std::array<float, 3> &target, const std::array<float, 3> &percent) {
        int bars_started = 0;
        int x = -0x3D;

        DrawMenuTree([&](ui::node::Control &parent) {
            for (int bar = 0; bar < 3; bar++) {
                x += 0xB5;

                if (bar != bars_started) {
                    break;
                }

                AnalyzeFill[bar] += 2.0f + (2.0f * static_cast<float>(ButtonAdd));
                float goal = target[bar];

                if (goal < AnalyzeFill[bar]) {
                    AnalyzeFill[bar] = goal;
                }

                float fill = AnalyzeFill[bar];
                float edge = 0.08f * fill;

                if (8.0f < edge) {
                    edge = 8.0f;
                }

                auto     top = static_cast<int>(306.0f - fill);
                CRect_i_ bar_destination;
                CRect_i_ bar_source;
                bar_source.x = 0;
                bar_source.y = (bar * 16) + 8;
                bar_source.width = 0x36;
                bar_source.height = 7;
                auto height = static_cast<int>(fill);
                bar_destination.x = x;
                bar_destination.y = top;
                bar_destination.width = 0x36;
                bar_destination.height = height;
                AddMenuSprite(parent, AnaBar, bar_destination, bar_source);
                AddMenuSprite(parent, AnaBar, CRect_i_(x, top, 0x36, static_cast<int>(edge)), CRect_i_(0, bar * 16, 0x36, 8));
                edge = 0.1f * AnalyzeFill[bar];

                if (!(AnalyzeFill[bar] <= 0.0f)) {
                    const CRect_i_ side(x + 0x36, static_cast<int>(static_cast<float>(top) + edge), 10, static_cast<int>(static_cast<float>(0x130 - top) - edge));
                    // A bar all but empty gives its side a height of -1, which retail's call draws mirrored; a control has no negative size.
                    if (side.height < 0) {
                        AddMenuDraw(parent, [side] { DrawMenu2DSprite(AnaBar, side, CRect_i_(0x56, 0x36, 10, 9), 0x80); });
                    } else {
                        AddMenuSprite(parent, AnaBar, side, CRect_i_(0x56, 0x36, 10, 9));
                    }
                }

                auto number = static_cast<int>(100.0f * AnalyzeFill[bar] / 144.0f);

                if (percent[bar] < static_cast<float>(number)) {
                    number = static_cast<int>(percent[bar]);
                }

                int digit_x = x + 0x1B;

                for (int digits = GetNumberKeta(number); digits != 0; digits--, digit_x -= 13) {
                    int digit = number % 10;
                    int u = digit * 13;
                    int v = 0x6F;

                    if (digit > 8) {
                        u = 0;
                        v = 0x5E;
                    }

                    AddMenuSprite(parent, AnaBar, CRect_i_(digit_x, top - 0x1E, 0x10, 0x18), CRect_i_(u, v, 13, 0x11)).modulate.a = MenuAlpha(0x8C);
                    number /= 10;
                }

                AddMenuSprite(parent, AnaBar, CRect_i_(x + 0x28, top - 0x1E, 0xF, 0x13), CRect_i_(13, 0x5E, 13, 0x11));

                if (0.4f * goal <= AnalyzeFill[bar]) {
                    bars_started++;
                }
            }
        });
    }
};

// The rest of the dungeon's HUD as it was drawn before its documents, word for word: the minimap and its symbols, the floor's card, a hit's number, the
// weapon's gauge and the target's.
struct RetailDungeon {
    inline static CTexture *TEX_WepGage = nullptr;

    static void DrawMiniMap(const CDungeonMap *map, float *pos, float angle) {
        int           status;
        unsigned char red;
        int           saved_map;
        int           saved_crystal;
        unsigned char green;
        unsigned char blue;
        int           row;
        int           col;
        int           direction;
        int           map_x;
        int           map_y;
        int           cellx;
        int           visible;
        int           show;
        float         player_screen_x;
        CTexture     *map_texture;
        CTexture     *symbol_texture;
        unsigned char alpha;
        int           masked;
        int           cell_no;
        CRect_i_      map_dst;
        CRect_i_      map_src;
        CRect_i_      player_dst;
        CRect_i_      player_src;
        CRect_i_      trap_dst;
        CRect_i_      trap_src;
        CRect_i_      box_dst;
        CRect_i_      box_src;
        CRect_i_      atra_dst;
        CRect_i_      atra_src;
        status = UserStatus->minimap_status;

        if (status == 3) {
            return;
        }

        constexpr std::array<unsigned char, 3> red_table = {0x20, 0x40, 0x60};
        constexpr std::array<unsigned char, 3> green_table = {0x60, 0x80, 0xA2};
        constexpr std::array<unsigned char, 3> blue_table = {0x40, 0x60, 0xA2};

        red = red_table[status];
        green = green_table[status];
        blue = blue_table[status];
        saved_map = BtEquipMap;
        saved_crystal = BtEquipMasuisyou;

        if (DebugStatus[3] != 0) {
            BtEquipMap = 1;
            BtEquipMasuisyou = 1;
        }

        ui::node::Root     root;
        ui::node::Control &parent = root.Content();

        visible = BtEquipMap ? 0 : 1;
        map_texture = TexManager.GetTexture("minimap1", -1);
        symbol_texture = TexManager.GetTexture("itempack", -1);

        for (row = 0; row < 20; row++) {
            for (col = 0; col < 20; col++) {
                cell_no = col + row * 20;
                masked = map->mask[cell_no];
                show = masked;

                if (visible == 0 && masked == 0) {
                    show = 1;
                    alpha = red;
                } else {
                    alpha = green;
                }

                if (map->cells[cell_no].parts_no != MAP_PARTS_NONE && show == 1) {
                    direction = map->cells[cell_no].direction + map->parts[map->cells[cell_no].parts_no].direction_offset;
                    map_src.x = (direction % 8) * 16;
                    map_src.y = (direction / 8) * 16;
                    map_src.width = 16;
                    map_src.height = 16;
                    map_dst.x = col * 16 + 380;
                    map_dst.y = row * 16 + 64;
                    map_dst.width = 16;
                    map_dst.height = 16;
                    ui::node::TextureRect &piece = AddMenuSprite(parent, map_texture, map_dst, map_src);
                    piece.sprite_call = ui::node::SpriteCall::Plain;
                    piece.modulate = MenuGrey(alpha, blue);
                }
            }
        }

        pos[0] *= 0.1f;
        pos[2] *= 0.1f;
        player_src.x = 88;
        player_src.y = 96;
        player_src.width = 12;
        player_src.height = 12;
        map_x = static_cast<int>(pos[2] + 64.0f + 8.0f);
        player_screen_x = pos[0] + 380.0f + 8.0f;
        map_y = static_cast<int>(player_screen_x);
        player_dst.x = static_cast<int>(player_screen_x);
        player_dst.y = map_x;
        player_dst.width = 12;
        player_dst.height = 12;
        // The player's arrow, turned about its middle by the menus' turned sprite.
        AddMenuSprite(parent, symbol_texture, player_dst, player_src).turn = ui::node::Turn{.pivot = {7.0f, 7.0f}, .angle = angle};

        for (int i = 0; i < 3; i++) {
            int cell;

            if (map->trap_circle[i].state == 0) {
                continue;
            }

            map_x = static_cast<int>(map->trap_circle[i].pos[0] * 0.1f);
            map_y = static_cast<int>(map->trap_circle[i].pos[2] * 0.1f);
            cellx = static_cast<int>((80.0f + map->trap_circle[i].pos[0]) / 160.0f);
            cell = cellx + static_cast<int>((80.0f + map->trap_circle[i].pos[2]) / 160.0f) * 20;
            show = map->mask[cell];

            if (BtEquipMasuisyou == 1) {
                show = 1;
            }

            if (map->cells[cell].parts_no != MAP_PARTS_NONE && show == 1) {
                trap_src.x = 88;
                trap_src.y = 112;
                trap_src.width = 8;
                trap_src.height = 8;
                trap_dst.x = map_x + 384;
                trap_dst.y = map_y + 68;
                trap_dst.width = 8;
                trap_dst.height = 8;
                AddMenuSpritePlain(parent, symbol_texture, trap_dst, trap_src, blue);
            }
        }

        for (int i = 0; i < 24; i++) {
            int cell;

            if (map->boxes[i].used == 0 || map->boxes[i].closed == 0) {
                continue;
            }

            map_x = static_cast<int>(map->boxes[i].pos[0] * 0.1f);
            map_y = static_cast<int>(map->boxes[i].pos[2] * 0.1f);
            cellx = static_cast<int>((80.0f + map->boxes[i].pos[0]) / 160.0f);
            cell = cellx + static_cast<int>((80.0f + map->boxes[i].pos[2]) / 160.0f) * 20;
            show = map->mask[cell];

            if (BtEquipMasuisyou == 1) {
                show = 1;
            }

            if (map->cells[cell].parts_no != MAP_PARTS_NONE && show == 1) {
                box_src.x = 80;
                box_src.y = 96;
                box_src.width = 8;
                box_src.height = 8;
                box_dst.x = map_x + 384;
                box_dst.y = map_y + 68;
                box_dst.width = 8;
                box_dst.height = 8;
                AddMenuSpritePlain(parent, symbol_texture, box_dst, box_src, blue);
            }
        }

        for (int i = 0; i < 8; i++) {
            int cell;

            if (map->atra[i].used == 0) {
                continue;
            }

            map_x = static_cast<int>(map->atra[i].pos[0] * 0.1f);
            map_y = static_cast<int>(map->atra[i].pos[2] * 0.1f);
            cellx = static_cast<int>((80.0f + map->atra[i].pos[0]) / 160.0f);
            cell = cellx + static_cast<int>((80.0f + map->atra[i].pos[2]) / 160.0f) * 20;
            show = map->mask[cell];

            if (BtEquipMasuisyou == 1) {
                show = 1;
            }

            if (map->cells[cell].parts_no != MAP_PARTS_NONE && show == 1) {
                atra_src.x = 72;
                atra_src.y = 104;
                atra_src.width = 8;
                atra_src.height = 8;
                atra_dst.x = map_x + 384;
                atra_dst.y = map_y + 68;
                atra_dst.width = 8;
                atra_dst.height = 8;
                AddMenuSpritePlain(parent, symbol_texture, atra_dst, atra_src, blue);
            }
        }

        root.Layout();
        root.Draw(*TreeCanvas());

        BtEquipMap = saved_map;
        BtEquipMasuisyou = saved_crystal;
    }

    static void DrawMapSymbol(CMonstorUnit *unit) {
        sceVu0FVECTOR position;
        CRect_i_      screen;
        CRect_i_      clip;
        CTexture     *texture = TexManager.GetTexture("itempack", -1);

        DrawMenuTree([&](ui::node::Control &parent) {
            for (int i = 0; i < 16; i++) {
                if (unit->monster[i].state != -1 && unit->monster[i].revealed != 0) {
                    bool draw = BtEquipMasuisyou != 0 || DebugStatus[3] != 0 || unit->monster[i].state == 2;

                    if (draw) {
                        CCharacter *character = &unit->chara[i][0];
                        character->GetPosition(position);
                        clip.x = 72;
                        clip.y = 96;
                        clip.width = 8;
                        clip.height = 8;
                        screen.x = static_cast<int>(0.1f * position[0]) + 384;
                        screen.y = static_cast<int>(0.1f * position[2]) + 68;
                        screen.width = 8;
                        screen.height = 8;
                        AddMenuSpritePlain(parent, texture, screen, clip, 0x80);
                    }
                }
            }
        });
    }

    static void MapSymbolDraw(const CRandomItem &items) {
        const auto &[id, amount, position] = std::tie(items.id, items.amount, items.position);

        CTexture *texture = TexManager.GetTexture("itempack", -1);

        DrawMenuTree([&](ui::node::Control &parent) {
            for (int i = 0; i < 32; i++) {
                if (id[i] != -1 && amount[i] == -1) {
                    int x = static_cast<int>(0.1f * (position[i][0] - 80.0f));
                    int y = static_cast<int>(0.1f * (position[i][2] - 80.0f));
                    AddMenuSpritePlain(parent, texture, CRect_i_(x + 0x184, y + 0x48, 8, 8), CRect_i_(0x50, 0x68, 8, 8), 0x80);
                }
            }
        });
    }

    static constexpr std::array<int, 7> center_us = {0xCE, 0x125, 0x101, 0x100, 0x87, 0x57, 0x101};
    static constexpr std::array<int, 7> center_fr = {0xCD, 0x113, 0xF8, 0xF8, 0xB2, 0x59, 0xFF};
    static constexpr std::array<int, 7> center_gr = {0xFE, 0x103, 0x13D, 0xFD, 0x78, 0x38, 0xFF};
    static constexpr std::array<int, 7> center_it = {0xCC, 0x129, 0xF3, 0xFF, 0xFA, 0x75, 0xF9};
    static constexpr std::array<int, 7> center_sp = {0xCE, 0x12C, 0xF2, 0xFA, 0x7C, 0xBA, 0xFA};

    static constexpr std::array<const std::array<int, 7> *, 7> center_ptr = {&center_sp, &center_us, &center_us, &center_fr, &center_gr, &center_it, &center_sp};

    static void StartMessageDraw(CTexture *texture, int dungeon, int floor, int ura, int alpha) {
        ScopedMenuTree tree;

        const std::array<int, 7> &centers = *center_ptr[LanguageCode];
        int                       x = centers[dungeon] + 0x82;

        AddMenuSpritePlain(tree.Parent(), texture, CRect_i_(0x82, 0xAA, 0x17C, 0x32), CRect_i_(0, 0, 0x17C, 0x32), static_cast<unsigned char>(alpha));

        floor++;

        if (dungeon == DUNGEON_GALLERY_OF_TIME) {
            floor = BtGetFloorLevel(floor - 1);
        }

        if (floor < 10) {
            x -= 0x13;
            const int ones_x = floor % 10 * 0x26;
            AddMenuSpritePlain(tree.Parent(), texture, CRect_i_(x, 0xAA, 0x26, 0x32), CRect_i_(ones_x, 0x32, 0x26, 0x32), static_cast<unsigned char>(alpha));
        }

        if (floor >= 10 && floor < 100) {
            x -= 0x26;
            const int tens_x = floor / 10 * 0x26;
            AddMenuSpritePlain(tree.Parent(), texture, CRect_i_(x, 0xAA, 0x26, 0x32), CRect_i_(tens_x, 0x32, 0x26, 0x32), static_cast<unsigned char>(alpha));
            const int ones_x = floor % 10 * 0x26;
            AddMenuSpritePlain(tree.Parent(), texture, CRect_i_(x + 0x26, 0xAA, 0x26, 0x32), CRect_i_(ones_x, 0x32, 0x26, 0x32), static_cast<unsigned char>(alpha));
        }

        if (floor >= 100) {
            const int hundreds = floor / 100;
            const int hundreds_x = hundreds * 0x26;

            floor -= hundreds * 100;
            AddMenuSpritePlain(tree.Parent(), texture, CRect_i_(x - 0x39, 0xAA, 0x26, 0x32), CRect_i_(hundreds_x, 0x32, 0x26, 0x32), static_cast<unsigned char>(alpha));
            const int tens_x = floor / 10 * 0x26;
            AddMenuSpritePlain(tree.Parent(), texture, CRect_i_(x - 0x13, 0xAA, 0x26, 0x32), CRect_i_(tens_x, 0x32, 0x26, 0x32), static_cast<unsigned char>(alpha));
            const int ones_x = floor % 10 * 0x26;
            AddMenuSpritePlain(tree.Parent(), texture, CRect_i_(x + 0x13, 0xAA, 0x26, 0x32), CRect_i_(ones_x, 0x32, 0x26, 0x32), static_cast<unsigned char>(alpha));
        }

        if (ura != 0) {
            AddMenuSpritePlain(tree.Parent(), texture, CRect_i_(0x10E, 0xE6, 0x64, 0x32), CRect_i_(0x114, 0x7C, 0x64, 0x32), static_cast<unsigned char>(alpha));
            return;
        }

        if (UserStatus->res_limit_zone_current >= 0) {
            AddMenuSpritePlain(tree.Parent(), texture, CRect_i_(0xC8, 0xE6, 0xF0, 0x32), CRect_i_(0, 0x7C, 0xF0, 0x32), static_cast<unsigned char>(alpha));
        }
    }

    static void HitValue(const CHitValue &value, const std::array<int, 4> &screen) {
        const auto &[digits, digit_angle, alpha, texel] = std::tie(value.digits, value.digit_angle, value.alpha, value.texel);
        ScopedMenuTree tree;
        CTexture      *digit_texture = TexManager.GetTexture("stayframe", -1);
        CTexture      *mark_texture = TexManager.GetTexture("itempack", -1);

        if (digits[0] == -2) {
            int bounce = static_cast<int>(48.0f * sinf(digit_angle[0]));
            AddMenuSpritePlain(tree.Parent(), mark_texture, CRect_i_(screen[0], screen[1] - bounce - 48, 72, 24), CRect_i_(0, 128, 72, 24), static_cast<u8>(alpha));
            return;
        }

        for (int place = 0; place < 5; place++) {
            if (digits[place] == -1) {
                continue;
            }

            int bounce = static_cast<int>(48.0f * sinf(digit_angle[place]));
            AddMenuSpritePlain(tree.Parent(), digit_texture, CRect_i_(screen[0] - place * texel.width, screen[1] - bounce - 48, texel.width, texel.height), CRect_i_(texel.x + digits[place] * texel.width, texel.y, texel.width, texel.height), static_cast<u8>(alpha));
        }
    }

    static void WeaponGauge(int gauge_alpha) {
        DrawMenuTree([&](ui::node::Control &parent) {
            const auto alpha = static_cast<unsigned char>(gauge_alpha);

            if (static_cast<int>(BtActStatus.action_gauge) >= 100) {
                if (BtActStatus.gauge_flash == 0) {
                    AddMenuSpritePlain(parent, TEX_WepGage, CRect_i_(0x28, SCREEN_HEIGHT - 0x34, 0x80, 0x1C), CRect_i_(0, 0, 0x80, 0x1C), alpha);
                } else {
                    AddMenuSpritePlain(parent, TEX_WepGage, CRect_i_(0x28, SCREEN_HEIGHT - 0x34, 0x80, 0x1C), CRect_i_(0, 0x1C, 0x80, 0x1C), alpha);
                }
            }

            float wear = BtActStatus.action_gauge;

            if (static_cast<int>(wear) < 100) {
                int left = static_cast<int>(wear);

                AddMenuSpritePlain(parent, TEX_WepGage, CRect_i_(0x28, SCREEN_HEIGHT - 0x34, 0x80, 0x1C), CRect_i_(0, 0x54, 0x80, 0x1C), alpha);
                AddMenuSpritePlain(parent, TEX_WepGage, CRect_i_(0x42, SCREEN_HEIGHT - 0x34, left, 0x1C), CRect_i_(0x1A, 0x38, left, 0x1C), alpha);
            }
        });
    }

    inline static spRGBA ELife1 = {.r = 0xFF, .g = 0x00, .b = 0x00, .a = 0x80};
    inline static spRGBA ELife2 = {.r = 0xFF, .g = 0xB4, .b = 0x00, .a = 0x80};
    inline static spRGBA ELifeB1 = {.r = 0x80, .g = 0x9B, .b = 0xFF, .a = 0x80};
    inline static spRGBA ELifeB2 = {.r = 0x80, .g = 0x9B, .b = 0xFF, .a = 0x80};
    inline static spRGBA ELifeN1 = {.r = 0x00, .g = 0x00, .b = 0x20, .a = 0x80};

    static void DrawTargetLife() {
        CRect_i_ border;
        CRect_i_ ground;
        CRect_i_ life;

        if (EnemyLifeGage.on == 0) {
            return;
        }

        if (EnemyLifeGage.draw == 0) {
            return;
        }

        s32 x = EnemyLifeGage.x - 32;

        EnemyLifeGage.y = (EnemyLifeGage.y >> 1) << 1;

        auto width = static_cast<s32>(64.0f / EnemyLifeGage.life_max * EnemyLifeGage.life);

        if (x >= 577 || x < 0) {
            return;
        }

        if (EnemyLifeGage.y >= 481 || EnemyLifeGage.y < 0) {
            return;
        }

        border.x = x - 1;
        border.y = EnemyLifeGage.y - 1;
        border.width = 66;
        border.height = 6;
        ground.x = x;
        ground.y = EnemyLifeGage.y;
        ground.width = 64;
        ground.height = 4;
        life.x = x;
        life.y = EnemyLifeGage.y;
        life.width = width;
        life.height = 4;

        DrawMenuTree([&](ui::node::Control &parent) {
            AddMenuGradation(parent, border, ELifeB1, ELifeB2, ELifeB1, ELifeB2);
            AddMenuGradation(parent, ground, ELifeN1, ELifeN1, ELifeN1, ELifeN1);
            AddMenuGradation(parent, life, ELife1, ELife2, ELife1, ELife2);
        });
    }
};

// The dungeon's HUD as it was drawn before its documents, word for word.
struct RetailHud {
    using StatusColorRgba = std::array<u8, 4>;

    inline static StatusColorRgba statusRGBColor_life = {0x40, 0xC1, 0x82, 0x80};
    inline static StatusColorRgba statusRGBColor_weapon = {0xFF, 0x80, 0x00, 0x80};
    inline static StatusColorRgba statusRGBColor_30 = {0xFF, 0x00, 0xC6, 0x80};
    inline static StatusColorRgba statusRGBColor_15 = {0xFF, 0x00, 0x00, 0x80};
    inline static StatusColorRgba statusRGBColor_life_2 = {0x00, 0x81, 0xFF, 0x80};
    inline static StatusColorRgba statusRGBColor_weapon_2 = {0xFF, 0x20, 0x00, 0x80};
    inline static StatusColorRgba statusRGBColor_30_2 = {0x3F, 0x00, 0x31, 0x80};
    inline static StatusColorRgba statusRGBColor_15_2 = {0x3F, 0x00, 0x00, 0x80};

    static u8 *BtGetStatusPal(int bar, float max, float value) {
        if (!(value <= 0.2f * max)) {
            return bar == 0 ? statusRGBColor_life.data() : statusRGBColor_weapon.data();
        }

        if (value <= 0.3f * max && !(value <= 0.15f * max)) {
            return statusRGBColor_30.data();
        }

        return statusRGBColor_15.data();
    }

    static u8 *BtGetStatusPal2(int bar, float max, float value) {
        if (!(value <= 0.2f * max)) {
            return bar == 0 ? statusRGBColor_life_2.data() : statusRGBColor_weapon_2.data();
        }

        if (value <= 0.3f * max && !(value <= 0.15f * max)) {
            return statusRGBColor_30_2.data();
        }

        return statusRGBColor_15_2.data();
    }

    static int AddValuePrint(ui::node::Control &parent, int x, int y, int value, int palette, unsigned char alpha) {
        CTexture *texture = TexManager.GetTexture("stayframe", -1);
        const int source_y = (palette * 12) + 0xB0;
        int       hundreds_shown = 0;
        int       digit = value / 100;

        if (digit > 0) {
            AddMenuSpritePlain(parent, texture, CRect_i_(x, y, 12, 12), CRect_i_(digit * 12, source_y, 12, 12), static_cast<unsigned char>(alpha));
            value -= digit * 100;
            x += 12;
            hundreds_shown++;
        }

        digit = value / 10;
        AddMenuSpritePlain(parent, texture, CRect_i_(x, y, 12, 12), CRect_i_(digit * 12, source_y, 12, 12), static_cast<unsigned char>(alpha));
        digit = value % 10;
        AddMenuSpritePlain(parent, texture, CRect_i_(x + 12, y, 12, 12), CRect_i_(digit * 12, source_y, 12, 12), static_cast<unsigned char>(alpha));
        return hundreds_shown + 2;
    }

    static void AddStatusBarFill(ui::node::Control &parent, int frame_y, int cells, float value, float max, spRGBA *left, spRGBA *right) {
        const int trough = cells * 4 - 5;
        const int length = std::clamp(static_cast<int>(static_cast<float>(trough) * value / max), 0, trough);

        AddMenuGradation(parent, CRect_i_(0x33, frame_y + 4, length, 7), *left, *right, *left, *right);
    }

    static void topStatusInfo(int y, int selected_item, int floor) {
        const int chara = UserStatus->cur_chara;
        if (chara < 0 || chara >= 6) {
            return;
        }

        const int weapon_slot = UserStatus->equipped_weapon_slot[chara];
        if (weapon_slot < 0 || weapon_slot >= 11) {
            return;
        }

        const int georama = UserStatus->cur_georama;
        if (georama < 0 || georama >= 7) {
            return;
        }

        ui::node::Root     root;
        ui::node::Control &parent = root.Content();

        y -= 10;
        y += BtActStatus.hud_shake_y;
        CTexture *icons = TexManager.GetTexture(const_cast<char *>("itempack"), -1);
        CTexture *frame = TexManager.GetTexture(const_cast<char *>("stayframe"), -1);

        float life = UserStatus->hp[chara];
        float life_max = UserStatus->max_hp[chara];
        int   length = static_cast<int>(0.74f * life_max);

        length = std::max(length, 2);

        int cells = (length >> 2) + 1;

        cells = std::max(cells, 2);

        int alpha = 0x80;

        if (life <= 0.2f * life_max) {
            alpha = statusAlarmRate;
        }

        auto *upper = reinterpret_cast<spRGBA *>(BtGetStatusPal(0, life_max, life));
        auto *lower = reinterpret_cast<spRGBA *>(BtGetStatusPal2(0, life_max, life));
        AddMenuSpritePlain(parent, icons, CRect_i_(0x30, y, 4, 0x10), CRect_i_(0x68, 0x70, 4, 0x10), static_cast<unsigned char>(alpha));

        for (int i = 0; i < cells - 2; i++) {
            AddMenuSpritePlain(parent, icons, CRect_i_(i * 4 + 0x34, y, 4, 0x10), CRect_i_(0x6C, 0x70, 4, 0x10), static_cast<unsigned char>(alpha));
        }

        AddMenuSpritePlain(parent, icons, CRect_i_((cells - 1) * 4 + 0x30, y, 4, 0x10), CRect_i_(0x70, 0x70, 4, 0x10), static_cast<unsigned char>(alpha));

        if (life > 0.0f) {
            AddStatusBarFill(parent, y, cells, life, life_max, upper, lower);
        }

        cells = (cells - 1) * 4 + 0x38;
        cells += AddValuePrint(parent, cells, y + 7, static_cast<int>(life), 0, alpha) * 10;
        AddMenuSpritePlain(parent, frame, CRect_i_(cells, y + 7, 0xC, 0xC), CRect_i_(0x78, 0xB0, 0xC, 0xC), static_cast<unsigned char>(alpha));
        AddValuePrint(parent, cells + 10, y + 7, static_cast<int>(life_max), 0, alpha);
        AddMenuSpritePlain(parent, icons, CRect_i_(0x20, y, 0x10, 0x10), CRect_i_(0x40, 0xA0, 0x10, 0x10), static_cast<unsigned char>(alpha));

        WEAPON_HAVE *weapon = &UserStatus->chara_weapons[chara][weapon_slot];
        float        durability_max = weapon->durability;
        float        durability = weapon->durability_f;
        float        bar = 1.4949495f * durability_max;
        length = static_cast<int>(bar);

        length = std::max(length, 2);

        cells = (length >> 2) + 2;

        cells = std::max(cells, 2);

        alpha = 0x80;

        if (durability <= 0.2f * durability_max) {
            alpha = statusAlarmRate;
        }

        upper = reinterpret_cast<spRGBA *>(BtGetStatusPal(1, durability_max, durability));
        lower = reinterpret_cast<spRGBA *>(BtGetStatusPal2(1, durability_max, durability));
        AddMenuSpritePlain(parent, icons, CRect_i_(0x30, y + 0x11, 4, 0x10), CRect_i_(0x68, 0x70, 4, 0x10), static_cast<unsigned char>(alpha));

        for (int i = 0; i < cells - 2; i++) {
            AddMenuSpritePlain(parent, icons, CRect_i_(i * 4 + 0x34, y + 0x11, 4, 0x10), CRect_i_(0x6C, 0x70, 4, 0x10), static_cast<unsigned char>(alpha));
        }

        AddMenuSpritePlain(parent, icons, CRect_i_((cells - 1) * 4 + 0x30, y + 0x11, 4, 0x10), CRect_i_(0x70, 0x70, 4, 0x10), static_cast<unsigned char>(alpha));

        if (durability > 0.0f) {
            AddStatusBarFill(parent, y + 0x11, cells, durability, durability_max, upper, lower);
        }

        int exp_max = GetWeaponMaxExp(weapon);
        int width = static_cast<int>(bar);
        AddMenuBox(parent, CRect_i_(0x340, ((y + 0x1F) >> 1) * 16, (width - 1) * 16, 0x10), 0x40, 0x40, 0x40, alpha);

        if (weapon->experience > 0) {
            int filled = static_cast<int>(static_cast<float>(weapon->experience) * (static_cast<float>(width) / static_cast<float>(exp_max)));
            AddMenuBox(parent, CRect_i_(0x340, ((y + 0x1F) >> 1) * 16, (filled - 1) * 16, 0x10), 0, 0xA2, 0xFF, alpha);
        }

        cells = (cells - 1) * 4 + 0x38;
        int shown = static_cast<int>(durability);

        if (durability - static_cast<float>(shown) > 0.0f) {
            shown++;
        }

        cells += AddValuePrint(parent, cells, y + 0x18, shown, 0, alpha) * 10;
        AddMenuSpritePlain(parent, frame, CRect_i_(cells, y + 0x18, 0xC, 0xC), CRect_i_(0x78, 0xB0, 0xC, 0xC), static_cast<unsigned char>(alpha));
        AddValuePrint(parent, cells + 10, y + 0x18, static_cast<int>(durability_max), 0, alpha);
        AddMenuSpritePlain(parent, icons, CRect_i_(0x20, y + 0x10, 0x10, 0x10), CRect_i_(0x40, 0xB0, 0x10, 0x10), static_cast<unsigned char>(alpha));

        float water_max = UserStatus->water_max[chara];
        float water = UserStatus->water_now[chara];
        alpha = 0x80;

        if (water < 0.15f * water_max) {
            alpha = statusAlarmRate;
        }

        AddMenuSpritePlain(parent, icons, CRect_i_(0x20, y + 0x22, 0x12, 0x14), CRect_i_(0x64, 0x84, 0x12, 0x14), static_cast<unsigned char>(alpha));
        int drops = static_cast<int>(water_max) / 10;

        for (cells = 0; cells < drops; cells++) {
            AddMenuSpritePlain(parent, icons, CRect_i_(cells * 0x12 + 0x32, y + 0x22, 0x12, 0x14), CRect_i_(0x64, 0x98, 0x12, 0x14), static_cast<unsigned char>(alpha));
        }

        if (static_cast<int>(water_max) % 10 != 0) {
            AddMenuSpritePlain(parent, icons, CRect_i_(drops * 0x12 + 0x32, y + 0x22, 0x12, 0x14), CRect_i_(0x64, 0xAC, 0x18, 0x14), static_cast<unsigned char>(alpha));
        }

        int full_drops = static_cast<int>(water) / 10;

        for (cells = 0; cells < full_drops; cells++) {
            AddMenuSpritePlain(parent, icons, CRect_i_(cells * 0x12 + 0x33, y + 0x22, 0x10, 0x14), CRect_i_(0, 0x48, 0x10, 0x14), static_cast<unsigned char>(0x50));
        }

        int leftover = static_cast<int>(water) % 10;

        if (leftover != 0) {
            const int drop_u = (3 - static_cast<int>(static_cast<float>(leftover) / 2.5f)) * 16;
            AddMenuSpritePlain(parent, icons, CRect_i_(full_drops * 0x12 + 0x33, y + 0x22, 0x10, 0x14), CRect_i_(drop_u, 0x48, 0x10, 0x14), static_cast<unsigned char>(0x50));
        }

        static float popupYRate = -PI;
        popupYRate += 0.20943952f;

        if (!(popupYRate < PI)) {
            popupYRate -= TWO_PI;
        }

        static float popupRGBRate = -PI;
        popupRGBRate += SIXTEENTH_PI;

        if (!(popupRGBRate < 0.0f)) {
            popupRGBRate -= PI;
        }

        ITEM_PACK *pack = &UserStatus->item_pack;

        for (int i = 0; i < 3; i++) {
            int bob = 0;
            int glow = 0;

            if (BtBySpeedFlag != 0 && pack->quick_item_slot[i] == ITEM_UNUSED_156) {
                glow = static_cast<int>(64.0f * std::sin(popupRGBRate)) + 0x3F;
                bob = 0;
            }

            AddMenuSpritePlain(parent, icons, CRect_i_(i * 40 + 0x126, y + 2, 0x24, 0x24), CRect_i_(0x24, 0x5C, 0x24, 0x24), static_cast<unsigned char>(glow + 0x80));

            if (pack->quick_item_slot[i] != -1) {
                AddMenuSpritePlain(parent, icons, CRect_i_(i * 40 + 0x128, y + 4 + bob, 0x1F, 0x1F), CRect_i_((i << 5) + 0x20, 0, 0x1F, 0x1F), 0x80);

                if (pack->quick_item_qty[i] > 1) {
                    int tens = pack->quick_item_qty[i] / 10;

                    if (tens > 0) {
                        AddMenuSpritePlain(parent, frame, CRect_i_(i * 40 + 0x12F, y + 0x17, 0xC, 0xC), CRect_i_(tens * 12, 0xD4, 0xC, 0xC), 0x80);
                    }

                    AddMenuSpritePlain(parent, frame, CRect_i_(i * 40 + 0x13B, y + 0x17, 0xC, 0xC), CRect_i_(pack->quick_item_qty[i] % 10 * 12, 0xD4, 0xC, 0xC), 0x80);
                }
            }
        }

        AddMenuSpritePlain(parent, icons, CRect_i_(0x1FC, y, 0x66, 0x29), CRect_i_(0x9A, 1, 0x66, 0x29), 0x80);

        if (BtUraDongeon != 0) {
            AddMenuSpritePlain(parent, icons, CRect_i_(0x23C, y, 0x26, 0x29), CRect_i_(0xDA, 0x2B, 0x26, 0x29), 0x80);
        }

        if (BtEquipMasuisyou != 0) {
            AddMenuSpritePlain(parent, icons, CRect_i_(0x1FE, y + 5, 0x20, 0x20), CRect_i_(0, 0xA0, 0x20, 0x20), 0x80);
        }

        if (BtEquipMap != 0) {
            AddMenuSpritePlain(parent, icons, CRect_i_(0x21E, y + 5, 0x20, 0x20), CRect_i_(0x20, 0xA0, 0x20, 0x20), 0x80);
        }

        int last_floor = maxFloorTbl__3[georama];

        if (floor + 1 == last_floor) {
            AddMenuSpritePlain(parent, frame, CRect_i_(0x23C, y + 0x12, 0x26, 0x11), CRect_i_(0x78, 0x9E, 0x26, 0x12), 0x80);
        } else {
            const int x = floor + 1 >= 10 ? 0x245 : 0x23F;

            int number_y = y + 0x12;

            if (floor + 1 >= 10) {
                AddMenuSpritePlain(parent, frame, CRect_i_(x - 4, number_y, 0xE, 0x11), CRect_i_((floor + 1) / 10 * 12, 0x9E, 0xC, 0x12), 0x80);
            }

            AddMenuSpritePlain(parent, frame, CRect_i_(x + 9, number_y, 0xE, 0x11), CRect_i_((floor + 1) % 10 * 12, 0x9E, 0xC, 0x12), 0x80);
        }

        selected_item *= 40;
        AddMenuSpritePlain(parent, frame, CRect_i_(selected_item + 0xFC, y, 0x10, 0x10), CRect_i_(0x4A, 0x48, 0x10, 0x10), 0x80);
        AddMenuSpritePlain(parent, frame, CRect_i_(selected_item + 0x113, y, 0x10, 0x10), CRect_i_(0x5A, 0x48, 0x10, 0x10), 0x80);
        AddMenuSpritePlain(parent, frame, CRect_i_(selected_item + 0xFC, y + 0x16, 0x10, 0x10), CRect_i_(0x4A, 0x58, 0x10, 0x10), 0x80);
        AddMenuSpritePlain(parent, frame, CRect_i_(selected_item + 0x113, y + 0x16, 0x10, 0x10), CRect_i_(0x5A, 0x58, 0x10, 0x10), 0x80);

        y -= BtActStatus.hud_shake_y;
        alpha = y + 0x6A;
        AddMenuSpritePlain(parent, icons, CRect_i_(0x18, 0x1AC, 0x2A, 0x1D), CRect_i_(0x78, 0x37, 0x2A, 0x1D), static_cast<unsigned char>(alpha));
        AddMenuSpritePlain(parent, icons, CRect_i_(0x45, 0x1A8, 0x2B, 0x10), CRect_i_(0xA2, 0x37, 0x2B, 0x10), static_cast<unsigned char>(alpha));
        int u = 0;
        int v = 0;
        int item = UserStatus->chara_weapons[chara][weapon_slot].item_no;

        if (item == defWeapon__2[chara] + 1) {
            v = 0x20;
        }

        if (item == defWeapon__2[chara]) {
            u = 0x20;
            v = 0x20;
        }

        AddMenuSpritePlain(parent, icons, CRect_i_(0x1D, 0x1A4, 0x20, 0x20), CRect_i_(u, v, 0x20, 0x20), static_cast<unsigned char>(alpha));

        root.Layout();
        root.Draw(*TreeCanvas());
    }

    static void BtStatusErrDraw(int y) {
        ScopedMenuTree tree;

        CTexture                                   *texture = TexManager.GetTexture("itempack", -1);
        constexpr std::array<int, 5>                status_flags = {AILMENT_FREEZE, AILMENT_STAMINA, AILMENT_POISON, AILMENT_CURSE, AILMENT_GOO};
        constexpr std::array<std::array<int, 2>, 5> icon_cells = {
            {
             {1, 0},
             {0, 1},
             {1, 1},
             {1, 2},
             {0, 2},
             }
        };
        const int status = UserStatus->ailments[static_cast<int>(UserStatus->cur_chara)];

        for (int icon = 4; icon >= 0; icon--) {
            if (status & status_flags[icon]) {
                AddMenuSpritePlain(tree.Parent(), texture, CRect_i_(430, y - 10, 62, 35), CRect_i_((icon_cells[icon][0] * 62) + 132, (icon_cells[icon][1] * 36) + 84, 62, 36), 0x80);
            }
        }
    }
};
#pragma clang diagnostic pop

} // namespace
}

namespace dc::test {

namespace {

using namespace dc::ui::node;

// A canvas that records each picture's kind and rectangle.
class RecordingCanvas final : public Canvas {
public:
    void DrawRect(const Rect2 &rect, const Color &) override { ops.push_back({"rect", rect}); }
    void DrawRectShaded(const Rect2 &rect, const Corners &colours) override {
        ops.push_back({.kind = "rect_shaded", .rect = rect, .corners = colours});
    }
    void DrawRectBox(const Rect2 &rect, const Color &color) override { ops.push_back({"rect_box", rect, {}, color, kNoPicture}); }
    void DrawTexture(const TextureRef &texture, const Rect2 &dest, const Rect2 &source, const Color &color) override {
        ops.push_back({"texture", dest, source, color, texture.id});
    }
    void DrawTextureAs(const TextureRef &texture, const Rect2 &dest, const Rect2 &source, const Color &color, SpriteCall call) override {
        ops.push_back({call == SpriteCall::Plain ? "plain" : call == SpriteCall::MenuColoured ? "coloured" : "texture", dest, source, color, texture.id});
    }
    void DrawTextureShaded(const TextureRef &texture, const Rect2 &dest, const Rect2 &source, const Corners &colours) override {
        ops.push_back({"shaded", dest, source, colours.top_left, texture.id, colours.bottom_right, colours});
    }
    void DrawTextureTurned(const TextureRef &texture, const Rect2 &dest, const Rect2 &source, const Color &color, const Turn &turn) override {
        ops.push_back({.kind = "turned", .rect = dest, .source = source, .color = color, .picture = texture.id, .turn = turn});
    }
    void DrawQuads(const TextureRef &, std::span<const QuadVertex>) override { ops.push_back({"quads", {}}); }
    void PushClip(const Rect2 &) override {}
    void PopClip() override {}

    static constexpr std::uint64_t kNoPicture = ~0ull; // A fill's, so it isn't taken for a picture that's missing.

    struct Op {
        std::string kind;
        Rect2       rect;
        Rect2       source{};
        Color       color{};
        std::uint64_t picture = 0;
        Color       right{};
        Corners     corners{};
        Turn        turn{};
    };
    std::vector<Op> ops;
};

// One of the game's own scenes, as shipped.
void ReadShipped(const char *name) {
    std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() / "gameplay/ui/scenes" / name);
    ParseSceneDocument(std::string(std::istreambuf_iterator<char>(file), {}));
}

// A piece drawn through the menus' own call, as painted, at an alpha of the game's.
void ExpectPainted(const RecordingCanvas::Op &op, int alpha) {
    EXPECT_EQ(op.kind, "texture");
    EXPECT_EQ(op.color.r, 1.0f);
    EXPECT_EQ(op.color.g, 1.0f);
    EXPECT_EQ(op.color.b, 1.0f);
    EXPECT_EQ(std::lround(op.color.a * 128.0f), alpha);
}

} // namespace

// While a canvas is set, retail's trees draw on it, the innermost one set; out of scope, the one before it again, and none after the last.
TEST(MenuTree, RetailTreesDrawOnTheCanvasSetWhileItIsInScope) {
    RecordingCanvas outer;
    RecordingCanvas inner;
    const auto      draw = [](float x) {
        game::DrawMenuTree([x](Control &parent) {
            auto &rect = parent.Add<ColorRect>();
            rect.SetPlace({x, 2.0f}, {4.0f, 4.0f});
        });
    };
    EXPECT_EQ(game::TreeCanvas(), nullptr);
    {
        const game::ScopedTreeCanvas set_outer(outer);
        draw(1.0f);
        {
            const game::ScopedTreeCanvas set_inner(inner);
            EXPECT_EQ(game::TreeCanvas(), &inner);
            draw(2.0f);
        }
        EXPECT_EQ(game::TreeCanvas(), &outer);
        draw(3.0f);
    }
    EXPECT_EQ(game::TreeCanvas(), nullptr);
    ASSERT_EQ(outer.ops.size(), 2u);
    EXPECT_EQ(outer.ops[0].rect.x, 1.0f);
    EXPECT_EQ(outer.ops[1].rect.x, 3.0f);
    ASSERT_EQ(inner.ops.size(), 1u);
    EXPECT_EQ(inner.ops[0].rect.x, 2.0f);
}

// A piece of no source size (retail stretches one texel) or of a negative rectangle (retail mirrors it) isn't drawn as a picture, which
// would draw the whole one or nothing: it's kept from drawing and a step in its place draws it through retail's call.
TEST(MenuTree, APieceOfNoSizeGoesToRetailsCall) {
    game::CTexture texture{};
    Root           root;
    Control       &parent = root.Content();
    game::AddMenuSprite(parent, &texture, game::CRect_i_(4, 4, 16, 16), game::CRect_i_(0, 0, 0, 16));
    game::AddMenuSprite(parent, &texture, game::CRect_i_(4, 4, 16, -1), game::CRect_i_(0, 0, 16, 16));
    game::AddMenuSprite(parent, &texture, game::CRect_i_(4, 4, 16, 16), game::CRect_i_(0, 0, 16, 16));
    ASSERT_EQ(parent.ChildCount(), 5u) << "each of the two a hidden picture and a step after it, then the whole piece";
    EXPECT_FALSE(parent.Child(0).visible);
    EXPECT_FALSE(parent.Child(2).visible);
    EXPECT_TRUE(parent.Child(4).visible);
}

// One of the game's screens from its document, placed in a retail tree: drawn where the tree reaches it, kept to the values set as it
// draws, its parts' pieces and its own drawing steps among the tree's.
TEST(MenuTree, AGameScreenDrawsFromItsDocumentWhereATreePlacesIt) {
    ParseSceneDocument(R"({ "schema_version": 2, "kind": "ui_scene", "id": "game:test_strip",
      "root": { "type": "control", "name": "strip", "bind": { "position": "at" }, "children": [
        { "type": "color_rect", "name": "fill", "position": [1, 2], "size": [10, 4], "color": [255, 0, 0] },
        { "type": "game_draw", "name": "own", "bind": { "draw": "own" } } ] } })");
    GameScreen      screen("game:test_strip");
    RecordingCanvas canvas;
    int             own = 0;
    {
        const game::ScopedTreeCanvas set(canvas);
        game::DrawMenuTree([&](Control &parent) {
            parent.Add<ColorRect>().SetPlace({0.0f, 0.0f}, {1.0f, 1.0f});
            game::AddGameScreen(parent, screen, [&own](ScreenValues &values) {
                values.Set("at", Vec2{100.0f, 50.0f});
                values.Set("own", ScreenStep([&own](Canvas &, const Color &) { own++; }));
            });
            parent.Add<ColorRect>().SetPlace({5.0f, 5.0f}, {1.0f, 1.0f});
        });
    }
    ASSERT_EQ(canvas.ops.size(), 3u);
    EXPECT_EQ(canvas.ops[0].rect.x, 0.0f);
    EXPECT_EQ(canvas.ops[1].rect, (Rect2{101.0f, 52.0f, 10.0f, 4.0f})) << "at its bound place, between the tree's own pieces";
    EXPECT_EQ(canvas.ops[2].rect.x, 5.0f);
    EXPECT_EQ(own, 1);
    ASSERT_NE(screen.Tree(), nullptr);
    EXPECT_NE(screen.Tree()->Find<ColorRect>("strip/fill"), nullptr) << "its controls stay, by their names, for whatever reaches them";

    GameScreen missing("game:test_missing");
    EXPECT_EQ(missing.Tree(), nullptr);
}

// A picture's rows cut it as retail's MenuTextureClip cuts a scrolling board's, wherever it stands.
TEST(MenuTree, APicturesRowsCutItAsRetailDoes) {
    game::CTexture texture{};
    for (int y = 60; y <= 240; y++) {
        int position = y;
        int v = 96;
        int length = 32;
        game::MenuTextureClip(position, v, length, 100, 200);
        Root  root;
        auto &picture = root.Content().Add<TextureRect>();
        picture.texture = GamePicture(&texture);
        picture.region = {64.0f, 96.0f, 32.0f, 32.0f};
        picture.frame_step = {32.0f, 0.0f};
        picture.frame = 2;
        picture.expand = true;
        picture.rows = Vec2{100.0f, 200.0f};
        picture.SetPlace({10.0f, static_cast<float>(y)}, {32.0f, 32.0f});
        root.Layout();
        RecordingCanvas canvas;
        root.Draw(canvas);
        ASSERT_EQ(canvas.ops.size(), 1u);
        EXPECT_EQ(canvas.ops[0].rect, (Rect2{10.0f, static_cast<float>(position), 32.0f, static_cast<float>(length)})) << y;
        EXPECT_EQ(canvas.ops[0].source, (Rect2{128.0f, static_cast<float>(v), 32.0f, static_cast<float>(length)})) << y << ", two frames on";
        // Upside down, what the top loses is the picture's bottom: its region is read from its bottom up.
        picture.flip_v = true;
        canvas.ops.clear();
        root.Draw(canvas);
        ASSERT_EQ(canvas.ops.size(), 1u);
        EXPECT_EQ(canvas.ops[0].rect, (Rect2{10.0f, static_cast<float>(position), 32.0f, static_cast<float>(length)})) << y;
        EXPECT_EQ(canvas.ops[0].source, (Rect2{128.0f, 96.0f + 32.0f - static_cast<float>(position - y), 32.0f, -static_cast<float>(length)})) << y;
    }
}

// The shipped icon and its mark, drawn by the game's own AddIconParts, against what retail's arithmetic drew: at every height about a
// board's edges, faded, and one after another on the same screen, so nothing of the last item's is left.
TEST(MenuTree, TheShippedItemIconDrawsWhatRetailDrew) {
    ReadShipped("game.item_mark.json");
    ReadShipped("game.item_icon.json");
    game::CTexture items{};
    game::CTexture weapons{};
    struct Icons {
        game::CTexture *item = game::ItemIcon;
        game::CTexture *weapon = game::WepIcon;
        ~Icons() {
            game::ItemIcon = item;
            game::WepIcon = weapon;
        }
    } icons;
    game::ItemIcon = &items;
    game::WepIcon = &weapons;

    constexpr int kTop = 100;
    constexpr int kBottom = 200;
    const auto    retail = [](int item, int y, int alpha, int value) {
        std::vector<RecordingCanvas::Op> ops;
        if (y < kTop - 31 || y > kBottom - 1) {
            return ops;
        }
        const auto add = [&](const char *kind, const TextureRef &picture, int x, int top, int u, int v, int width, int height, int level) {
            ops.push_back({kind, Rect2{static_cast<float>(x), static_cast<float>(top), static_cast<float>(width), static_cast<float>(height)},
                           Rect2{static_cast<float>(u), static_cast<float>(v), static_cast<float>(width), static_cast<float>(height)},
                           Color{1.0f, 1.0f, 1.0f, static_cast<float>(level) / 128.0f}, picture.id});
        };
        int u = 0;
        int v = 0;
        const TextureRef icon = GamePicture(game::RetCTex(static_cast<short>(item), u, v));
        int position = y;
        int length = 32;
        game::MenuTextureClip(position, v, length, kTop, kBottom);
        add("plain", icon, 42, position + 1, u, v, 32, length, alpha * 0x50 >> 7);
        add("texture", icon, 40, position, u, v, 32, length, alpha);
        if (0 < value && item::AttachmentRoll(item) >= 0) {
            int number_y = y + 10;
            int number_v = 0xB0;
            int height = 0x14;
            game::MenuTextureClip(number_y, number_v, height, kTop, kBottom - 2);
            if (number_y < kBottom) {
                add("texture", MenuPicture("stayframe"), 52, number_y, (value - 1) * 0x12 + 0x84, number_v, 0x12, height, alpha);
            }
        }
        if (item == game::ITEM_ATTACH_SYNTHESIS_SPHERE) {
            const TextureRef held = GamePicture(game::RetCTex(static_cast<short>(value), u, v));
            position = y;
            length = 32;
            game::MenuTextureClip(position, v, length, kTop, kBottom);
            add("texture", held, 40, position, u, v, 32, length, alpha);
        }
        return ops;
    };
    const struct {
        int item;
        int value;
    } cases[] = {
        {game::ITEM_ATTACH_SYNTHESIS_SPHERE, game::ITEM_WEAPON_START},
        {game::ITEM_BREAD, 0},
        {game::ITEM_ATTACH_ATTACK, 3},
        {game::ITEM_ATTACH_ATTACK, 0},
        {game::ITEM_ATTACH_MAGICAL_POWER, 1},
        {game::ITEM_ATTACH_FIRE, 2},
    };
    for (const int alpha : {0x80, 0x41}) {
        for (int y = kTop - 34; y <= kBottom + 2; y++) {
            for (const auto &[item, value] : cases) {
                RecordingCanvas canvas;
                {
                    const game::ScopedTreeCanvas set(canvas);
                    game::DrawMenuTree([&](Control &parent) { game::AddIconParts(parent, item, 40, y, kTop, kBottom, alpha, value); });
                }
                const auto expected = retail(item, y, alpha, value);
                ASSERT_EQ(canvas.ops.size(), expected.size()) << "item " << item << " at " << y;
                for (std::size_t i = 0; i < expected.size(); i++) {
                    EXPECT_EQ(canvas.ops[i].kind, expected[i].kind) << "item " << item << " at " << y << ", piece " << i;
                    EXPECT_EQ(canvas.ops[i].picture, expected[i].picture) << "item " << item << " at " << y << ", piece " << i;
                    EXPECT_EQ(canvas.ops[i].rect, expected[i].rect) << "item " << item << " at " << y << ", piece " << i;
                    EXPECT_EQ(canvas.ops[i].source, expected[i].source) << "item " << item << " at " << y << ", piece " << i;
                    EXPECT_EQ(std::lround(canvas.ops[i].color.a * 128.0f), std::lround(expected[i].color.a * 128.0f)) << "piece " << i;
                    EXPECT_EQ(canvas.ops[i].color.r, i == 0 ? 0.0f : 1.0f) << "the shadow's black";
                }
            }
        }
    }

    // The mark alone, as the weapon menu's slots draw it over an icon of their own.
    RecordingCanvas canvas;
    {
        const game::ScopedTreeCanvas set(canvas);
        game::DrawMenuTree([](Control &parent) { game::AddMenuAttachNumber(parent, 40, 50, 0, 0x280, game::ITEM_ATTACH_ATTACK, 3, 0x41); });
    }
    ASSERT_EQ(canvas.ops.size(), 1u);
    EXPECT_EQ(canvas.ops[0].picture, MenuPicture("stayframe").id);
    ExpectPainted(canvas.ops[0], 0x41);
    EXPECT_EQ(canvas.ops[0].rect, (Rect2{52.0f, 60.0f, 18.0f, 20.0f}));
    EXPECT_EQ(canvas.ops[0].source, (Rect2{168.0f, 176.0f, 18.0f, 20.0f}));
}

// The trash can as shipped, through a whole throw, under the cursor and left alone; and the page arrows, bobbing.
TEST(MenuTree, TheShippedTrashCanAndPageArrowsDrawWhatRetailDrew) {
    ReadShipped("game.trash_can.json");
    ReadShipped("game.page_arrows.json");
    const auto drawn = [](auto &&draw) {
        RecordingCanvas              canvas;
        const game::ScopedTreeCanvas set(canvas);
        draw();
        return canvas.ops;
    };
    const std::uint64_t board_picture = MenuPicture("perbrd").id;
    struct Globals {
        game::PERSONAL_BOARD *board = game::PerBoardPt;
        decltype(game::CursorVibeCnt) count = game::CursorVibeCnt;
        ~Globals() {
            game::PerBoardPt = board;
            game::CursorVibeCnt = count;
        }
    } globals;
    auto board = std::make_unique<game::PERSONAL_BOARD>();
    game::PerBoardPt = board.get();
    const auto can = [&](int u) {
        const auto ops = drawn([] { game::CommonTrushDraw(0x232, 0x10C, 0x41); });
        ASSERT_EQ(ops.size(), 1u);
        EXPECT_EQ(ops[0].picture, board_picture);
        EXPECT_EQ(ops[0].rect, (Rect2{562.0f, 269.0f, 48.0f, 47.0f}));
        EXPECT_EQ(ops[0].source, (Rect2{static_cast<float>(u), 144.0f, 48.0f, 48.0f}));
        ExpectPainted(ops[0], 0x41);
    };
    board->cursor_area = game::PERSONAL_BOARD_AREA_CELLS;
    can(0x190);
    board->cursor_area = game::PERSONAL_BOARD_AREA_TRASH;
    can(0x130);
    board->trash_anim = 1;
    for (int frame = 0; frame <= 16; frame++) {
        SCOPED_TRACE(frame);
        EXPECT_EQ(board->trash_frame, frame);
        can(frame <= 3 || frame > 12 ? 0x160 : frame > 6 && frame <= 9 ? 0x1C0 : 0x190);
    }
    EXPECT_EQ(board->trash_anim, 0) << "the throw over";
    EXPECT_EQ(board->trash_frame, 0);

    for (int count = 0; count < 160; count++) {
        SCOPED_TRACE(count);
        game::CursorVibeCnt = count;
        const auto ops = drawn([] { game::DrawBtlMenuLRCursor(0x146, 0x2A, 0xE6, 0x41); });
        const int  y = static_cast<int>(42.0f + 4.0f * sinf(static_cast<float>(game::PI * (static_cast<double>(count % 79) - 40.0) / 40.0)));
        ASSERT_EQ(ops.size(), 2u);
        for (int i = 0; i < 2; i++) {
            EXPECT_EQ(ops[i].picture, board_picture);
            EXPECT_EQ(ops[i].rect, (Rect2{326.0f + 230.0f * static_cast<float>(i), static_cast<float>(y), 26.0f, 24.0f}));
            EXPECT_EQ(ops[i].source, (Rect2{98.0f + 26.0f * static_cast<float>(i), 20.0f, 26.0f, 24.0f}));
            ExpectPainted(ops[i], 0x41);
        }
    }
}

// The active items as shipped: a stack, an empty slot and a single item, then others in their places.
TEST(MenuTree, TheShippedActiveItemsDrawWhatRetailDrew) {
    for (const char *name : {"game.item_mark.json", "game.item_icon.json", "game.active_items.json"}) {
        ReadShipped(name);
    }
    game::CTexture items{};
    auto           pack = std::make_unique<game::ITEM_PACK>();
    struct Globals {
        game::CTexture  *item = game::ItemIcon;
        game::ITEM_PACK *pack = game::MenuItemPackPt;
        s32              block = game::ItemMenuWeaponIconReadBlock;
        s32              mode = game::BtlMenuMode;
        ~Globals() {
            game::ItemMenuWeaponIconReadBlock = block;
            game::BtlMenuMode = mode;
            game::ItemIcon = item;
            game::MenuItemPackPt = pack;
        }
    } globals;
    game::ItemIcon = &items;
    game::MenuItemPackPt = pack.get();
    game::ItemMenuWeaponIconReadBlock = -1; // No texture blocks here to reload.
    game::BtlMenuMode = game::BATTLE_MENU_MODE_TOWN; // The dungeon's copies the icons for its status.
    GameScreen screen("game:active_items");
    const auto draw_active_items = [&](int x, int y, int alpha) {
        screen.Values().Set("position", Vec2{static_cast<float>(x), static_cast<float>(y)});
        screen.Values().Set("alpha", static_cast<double>(game::MenuAlpha(alpha)));
        game::SetActiveItems(screen.Values(), "", y);
        game::DrawGameScreen(screen);
    };
    struct Slot {
        int item;
        int count;
    };
    const std::uint64_t status = MenuPicture("status").id;
    const std::uint64_t board = MenuPicture("perbrd").id;
    const std::array<std::array<Slot, 3>, 2> rows = {{{{{game::ITEM_BREAD, 12}, {-1, 5}, {game::ITEM_DUNGEON_START, 1}}},
                                                      {{{-1, 0}, {game::ITEM_BREAD, 2}, {-1, 0}}}}};
    for (const auto &row : rows) {
        for (std::size_t i = 0; i < row.size(); i++) {
            pack->quick_item_slot[i] = static_cast<s16>(row[i].item);
            pack->quick_item_qty[i] = static_cast<s16>(row[i].count);
        }
        RecordingCanvas canvas;
        {
            const game::ScopedTreeCanvas set(canvas);
            draw_active_items(0x3A, 0x4A, 0x80);
        }
        std::size_t at = 0;
        const auto  expect = [&](std::uint64_t picture, const Rect2 &dest, const Rect2 &source) {
            ASSERT_LT(at, canvas.ops.size());
            ExpectPainted(canvas.ops[at], 0x80);
            EXPECT_EQ(canvas.ops[at].picture, picture) << "piece " << at;
            EXPECT_EQ(canvas.ops[at].rect, dest) << "piece " << at;
            EXPECT_EQ(canvas.ops[at].source, source) << "piece " << at;
            at++;
        };
        expect(status, {0x3A + 0xE, 0x4A + 1, 0xE0, 0x4F}, {0, 0, 0xE0, 0x50});
        for (std::size_t i = 0; i < row.size(); i++) {
            if (row[i].item < game::ITEM_DUNGEON_START) {
                continue;
            }
            const float x = static_cast<float>(0x3A + 0x22 + (i << 6));
            const float y = 0x4A + 0x1F;
            expect(status, {x, y, 0x2C, 0x2C}, {0x128, 0, 0x2C, 0x2C});
            int u = 0;
            int v = 0;
            ASSERT_EQ(game::RetCTex(static_cast<short>(row[i].item), u, v), &items);
            const Rect2 cell{static_cast<float>(u), static_cast<float>(v), 32.0f, 32.0f};
            ASSERT_LT(at, canvas.ops.size());
            EXPECT_EQ(canvas.ops[at].kind, "plain") << "its shadow";
            EXPECT_EQ(canvas.ops[at].rect, (Rect2{x + 8, y + 7, 32, 32}));
            EXPECT_EQ(std::lround(canvas.ops[at].color.a * 128.0f), 0x50);
            at++;
            expect(GamePicture(&items).id, {x + 6, y + 6, 32, 32}, cell);
            float right = x + 0x26;
            for (int count = row[i].count >= 2 ? row[i].count : 0; count > 0; count /= 10) {
                right -= 12;
                expect(board, {right, y + 0x1E, 12, 11}, {static_cast<float>(0x90 + 12 * (count % 10)), 0xDC, 12, 12});
            }
        }
        EXPECT_EQ(at, canvas.ops.size()) << "and nothing of an empty slot's, nor of what it held before";
    }

    // An item with no picture, where one with a picture was: its frame and count alone; and the whole row faded.
    game::ItemIcon = nullptr;
    pack->quick_item_slot[0] = static_cast<s16>(game::ITEM_BREAD);
    pack->quick_item_qty[0] = 3;
    pack->quick_item_slot[1] = -1;
    RecordingCanvas faded;
    {
        const game::ScopedTreeCanvas set(faded);
        draw_active_items(0x3A, 0x4A, 0x41);
    }
    ASSERT_EQ(faded.ops.size(), 3u) << "the plate, a frame and a count of one digit";
    for (const auto &op : faded.ops) {
        ExpectPainted(op, 0x41);
    }
    EXPECT_EQ(faded.ops[1].source, (Rect2{0x128, 0, 0x2C, 0x2C}));
    EXPECT_EQ(faded.ops[2].picture, board);
}

// The item board's frame, scroll bar and count as shipped, from a sheet their caller gives, against retail's arithmetic.
TEST(MenuTree, TheShippedBoardPartsDrawWhatRetailDrew) {
    for (const char *name : {"game.board_frame.json", "game.board_scroll_bar.json", "game.board_count.json"}) {
        ReadShipped(name);
    }
    game::CTexture      sheet{};
    const std::uint64_t picture = GamePicture(&sheet).id;
    const auto          drawn = [](auto &&draw) {
        RecordingCanvas              canvas;
        const game::ScopedTreeCanvas set(canvas);
        draw();
        return canvas.ops;
    };
    const auto expect = [&](const std::vector<RecordingCanvas::Op> &ops, const std::vector<std::pair<Rect2, Rect2>> &pieces) {
        ASSERT_EQ(ops.size(), pieces.size());
        for (std::size_t i = 0; i < ops.size(); i++) {
            ExpectPainted(ops[i], 0x41);
            EXPECT_EQ(ops[i].picture, picture) << i;
            EXPECT_EQ(ops[i].rect, pieces[i].first) << i;
            EXPECT_EQ(ops[i].source, pieces[i].second) << i;
        }
    };
    constexpr float x = 340;
    constexpr float y = 120;
    expect(drawn([&] { game::PersonalBoardDrawWaku(340, 120, &sheet, 0x41); }), {
                                                                                    {{x, y + 1, 0x14, 0xBF},           {0, 0, 0x14, 0xC0}      },
                                                                                    {{x + 0x14, y + 1, 0xC8, 0x14},    {0x14, 0, 0xC8, 0x14}   },
                                                                                    {{x + 0xDC, y + 1, 0x24, 0xBF},    {0xDC, 0, 0x24, 0xC0}   },
                                                                                    {{x + 0x14, y + 0xA1, 0xC8, 0x1F}, {0x14, 0xA0, 0xC8, 0x20}}
    });

    for (const int count : {3, 15, 60, 120}) {
        float scroll = 130.0f;
        float retail = scroll;
        for (int step = 0; step < 40; step++) {
            SCOPED_TRACE(count * 100 + step);
            const unsigned char top_row = step < 20 ? 2 : 0;
            const int           rows = std::max(count / 5, 1);
            int                 length = static_cast<int>(456.0f / rows - 8.0f);
            if (114.0f < static_cast<float>(length)) {
                length = 0x69;
            }
            const float to = static_cast<float>(120 + 0x16) + 114.0f * top_row / rows;
            retail = retail + (to - retail) / 4.0f;
            const auto row = [](float at) { return static_cast<float>(static_cast<int>(at)); };
            expect(drawn([&] { game::PersonalBoardScrlBarDraw(count, 340, 120, scroll, top_row, &sheet, 0x41); }),
                   {
                       {{x + 0xE8, row(retail), 8, 4},                                         {0xAE, 0x14, 8, 4}},
                       {{x + 0xE8, row(4.0f + retail), 8, static_cast<float>(length + 1)},     {0xAE, 0x18, 8, 4}},
                       {{x + 0xE8, row(4.0f + retail + static_cast<float>(length)), 8, 4},     {0xAE, 0x1C, 8, 4}}
            });
            EXPECT_EQ(scroll, retail);
        }
    }

    // The count, on the Atla board: how many parts are held of the room there is, the hand's counted.
    struct Board {
        game::PERSONAL_BOARD *was = game::PerBoardPt;
        ~Board() { game::PerBoardPt = was; }
    } restore;
    auto board = std::make_unique<game::PERSONAL_BOARD>();
    game::PerBoardPt = board.get();
    board->menu_kind = game::PERSONAL_BOARD_ATLA;
    board->page = game::BOARD_PAGE_ATLA_VILLAGE;
    std::vector<std::remove_pointer_t<decltype(board->atla_elements)>> parts(120, -1);
    parts[0] = parts[5] = parts[7] = 1;
    board->atla_elements = parts.data();
    const auto digit = [&](float right, float top, int value, float row) {
        return std::pair{Rect2{right - 12, top, 12, 11}, Rect2{static_cast<float>(0x90 + 12 * value), row, 12, 12}};
    };
    const std::pair<Rect2, Rect2> badge{{x + 0xD2, y - 0x27, 0x30, 0x2F}, {0x100, 0x90, 0x30, 0x30}};
    const float                   right = x + 0xF7 + 2;
    for (const int hand : {-1, 4}) {
        board->held_item.item_no = static_cast<s16>(hand);
        expect(drawn([&] { game::PersonalBoardMaxDraw(120, 340, 120, &sheet, 0x41); }),
               {badge, digit(right + 1, y - 0xE, 0, 0xDC), digit(right - 10, y - 0xE, 2, 0xDC), digit(right - 21, y - 0xE, 1, 0xDC),
                digit(x + 0xF4 + 1, y - 0x22, hand < 0 ? 3 : 4, 0xDC)});
    }

    // An item board: its room without the Atla board's shift, and what's held in the other digits once it's more than fits.
    struct Save {
        game::CSaveData *was = game::SaveData;
        ~Save() { game::SaveData = was; }
    } restore_save;
    auto save = std::make_unique<game::CSaveData>();
    game::SaveData = save.get();
    game::ITEM_PACK &pack = save->GetDngStatus()->item_pack;
    std::ranges::fill(pack.item, static_cast<s16>(-1));
    std::ranges::fill(pack.quick_item_slot, static_cast<s16>(-1));
    pack.num = 2;
    board->menu_kind = game::PERSONAL_BOARD_ITEM;
    board->page = game::BOARD_PAGE_ITEM;
    board->held_item.item_no = -1;
    const auto count = [&](game::CTexture *from) { return drawn([&] { game::PersonalBoardMaxDraw(2, 340, 120, from, 0x41); }); };
    for (const int held : {2, 3}) {
        pack.item[held - 1] = static_cast<s16>(game::ITEM_BREAD);
        pack.item[0] = static_cast<s16>(game::ITEM_BREAD);
        expect(count(&sheet), {badge, digit(x + 0xF7 + 1, y - 0xE, 2, 0xDC), digit(x + 0xF4 + 1, y - 0x22, held, held > 2 ? 0xE8 : 0xDC)});
    }
    for (const auto &op : count(nullptr)) {
        EXPECT_EQ(op.picture, 0u) << "no sheet: none of the last one's";
    }
}

// The board's tabs as shipped: the item board's, lit and dimmed, with and without the page's name; and the Georama parts', for every
// village's page and however many are reached, against retail's own loop.
TEST(MenuTree, TheShippedTabsDrawWhatRetailDrew) {
    ReadShipped("game.board_tabs.json");
    ReadShipped("game.village_tabs.json");
    struct Globals {
        game::PERSONAL_BOARD *board = game::PerBoardPt;
        game::CSaveData      *save = game::SaveData;
        game::CTexture       *bar = game::VillageBar;
        game::CTexture       *names = game::VillageName;
        ~Globals() {
            game::PerBoardPt = board;
            game::SaveData = save;
            game::VillageBar = bar;
            game::VillageName = names;
        }
    } globals;
    auto board = std::make_unique<game::PERSONAL_BOARD>();
    game::PerBoardPt = board.get();
    game::CTexture sheet{};
    game::CTexture bar{};
    game::CTexture names{};
    bar.block = -1; // No texture blocks here to reload.
    game::VillageBar = &bar;
    game::VillageName = &names;

    constexpr float x = 340;
    constexpr float y = 120;
    using Op = RecordingCanvas::Op;
    const auto drawn = [&](int tag, int shift) {
        RecordingCanvas              canvas;
        const game::ScopedTreeCanvas set(canvas);
        game::PersonalBoardTagDraw(tag, 340, 120, &sheet, shift, 0x41);
        return canvas.ops;
    };
    const auto op = [](const char *kind, const game::CTexture &from, const Rect2 &dest, const Rect2 &source, float grey = 1.0f) {
        return Op{kind, dest, source, Color{grey, grey, grey, 0x41 / 128.0f}, GamePicture(&from).id};
    };
    const auto compare = [](const std::vector<Op> &ops, const std::vector<Op> &expected) {
        ASSERT_EQ(ops.size(), expected.size());
        for (std::size_t i = 0; i < ops.size(); i++) {
            SCOPED_TRACE(i);
            EXPECT_EQ(ops[i].kind, expected[i].kind);
            EXPECT_EQ(ops[i].picture, expected[i].picture);
            EXPECT_EQ(ops[i].rect, expected[i].rect);
            EXPECT_EQ(ops[i].source, expected[i].source);
            EXPECT_EQ(ops[i].color.r, expected[i].color.r);
            EXPECT_EQ(ops[i].color.b, expected[i].color.b);
            EXPECT_EQ(std::lround(ops[i].color.a * 128.0f), 0x41);
        }
    };

    constexpr float widths[3] = {0x34, 0x45, 0x4E};
    constexpr float sources[3] = {0x00, 0x34, 0x79};
    constexpr float offsets[3] = {2, -8, -16};
    for (const auto kind : {game::PERSONAL_BOARD_ITEM, game::PERSONAL_BOARD_WEAPON_ATTACH}) {
        board->menu_kind = kind;
        for (int tag = 0; tag < 3; tag++) {
            for (const int shift : {0, 12}) {
                SCOPED_TRACE(tag * 100 + shift);
                std::vector<Op> expected;
                for (int other = 0; other < 3; other++) {
                    if (other != tag) {
                        expected.push_back(op("plain", sheet, {x, y - 0x2E, 0x100, 0x2F}, {0x100, static_cast<float>(other * 0x30), 0x100, 0x30},
                                              kind == game::PERSONAL_BOARD_ITEM ? 1.0f : 0.5f));
                    }
                }
                expected.push_back(op("texture", sheet, {x, y - 0x2E, 0x100, 0x2F}, {0x100, static_cast<float>(tag * 0x30), 0x100, 0x30}));
                if (shift == 0) {
                    expected.push_back(op("texture", sheet, {x + 0x12 + static_cast<float>(tag * 0x44) + offsets[tag], y - 0x4B, widths[tag], 0x1B},
                                          {sources[tag], 0xC0, widths[tag], 0x1C}));
                }
                compare(drawn(tag, shift), expected);
            }
        }
    }

    board->menu_kind = game::PERSONAL_BOARD_ATLA;
    for (int reached = 0; reached < 6; reached++) {
        const auto save = std::make_unique<game::CSaveData>();
        game::SaveData = save.get();
        save->QuestDungeon(reached, 1);
        const int max_village = game::GetAtoraMaxVillage();
        ASSERT_EQ(max_village, reached + 3);
        for (int tag = 3; tag <= 8; tag++) {
            SCOPED_TRACE(reached * 10 + tag);
            std::vector<Op> expected;
            bool            last = false;
            int             village = 2;
            int             step = 1;
            int             count = 0;
            while (step != 0) {
                village += step;
                village = std::min(village, max_village);
                if (village == tag) {
                    if ((step == 1 && village == max_village) || step == -1) {
                        last = true;
                    } else if (step == 1) {
                        step = -1;
                        village = max_village;
                    }
                }
                const int index = village - 3;
                if (last) {
                    expected.push_back(op("texture", bar, {x, y - 0x12, 0x100, 0x13}, {0, 0x90, 0x100, 0x14}));
                }
                expected.push_back(op("plain", bar, {x + static_cast<float>(index * 0x1A), y - 0x2E, 0x60, 0x2F},
                                      {static_cast<float>((index % 2) * 0x60), static_cast<float>((index >> 1) * 0x30), 0x60, 0x30}));
                if (last || ++count >= 7) {
                    break;
                }
            }
            expected.push_back(op("texture", names, {x, y - 0x59, 0x100, 0x27}, {0, static_cast<float>((tag - 3) * 0x28), 0x100, 0x28}));
            compare(drawn(tag, 0), expected);
        }
    }

    // Without the names' sheet the tabs alone, none of the last name; without the tabs' own, nothing.
    const auto last_save = std::make_unique<game::CSaveData>();
    game::SaveData = last_save.get();
    const std::size_t pieces = drawn(3, 0).size();
    game::VillageName = nullptr;
    const auto unnamed = drawn(3, 0);
    EXPECT_EQ(std::ranges::count(unnamed, GamePicture(&bar).id, &Op::picture), static_cast<std::ptrdiff_t>(pieces - 1));
    EXPECT_EQ(std::ranges::count(unnamed, GamePicture(&names).id, &Op::picture), 0);
    game::VillageBar = nullptr;
    EXPECT_TRUE(drawn(3, 0).empty());
}

// The board's cells as shipped, scrolled through every height, with each kind of line between them, against retail's own loop.
TEST(MenuTree, TheShippedBoardCellsDrawWhatRetailDrew) {
    ReadShipped("game.board_cells.json");
    game::CTexture      sheet{};
    const std::uint64_t picture = GamePicture(&sheet).id;
    constexpr int       kTop = 129;
    constexpr int       kBottom = 289;
    struct Piece {
        Rect2 dest;
        Rect2 source;
        int   left;
        int   right;
    };
    for (int mark = 0; mark < 3; mark++) {
        for (int y = kTop - 26 * 40; y <= kBottom + 45; y++) {
            SCOPED_TRACE(std::format("mark {} at {}", mark, y));
            std::vector<Piece> expected;
            const auto         strip = [&](int x, int at, int v, int height) {
                game::MenuTextureClip(at, v, height, kTop, kBottom);
                // As retail steps them, word for word: the first step is taken twice before it shrinks.
                int step = 9;
                int upper = 0x80;
                int lower = 0x80 - step;
                for (int i = 0; i < 5; i++) {
                    expected.push_back({Rect2{static_cast<float>(x + i * 40), static_cast<float>(at), 40, static_cast<float>(height)},
                                        Rect2{0x20, static_cast<float>(v), 40, static_cast<float>(height)}, upper, lower});
                    upper = lower;
                    lower = lower - step;
                    step--;
                }
            };
            int row_y = y;
            for (int row = 0; row < 26; row++) {
                if (!(row_y < kTop - 39 || row_y > kBottom - 1)) {
                    strip(360, row_y, 0x14, 0x28);
                }
                const bool lined = mark == 1 ? row == 2 : mark == 2 && row % 2 == 0 && row != 0;
                if (lined && kTop <= row_y - 8 + 0x10 && row_y - 8 < kBottom) {
                    strip(356, row_y - 8, 0x3C, 0x10);
                }
                row_y += 0x28;
                if (kBottom < row_y) {
                    break;
                }
            }
            RecordingCanvas canvas;
            {
                const game::ScopedTreeCanvas set(canvas);
                game::DrawMenuTree([&](Control &parent) { game::AddPersonalBoardCells(parent, mark, 360, y, kTop, kBottom, &sheet, 0x41); });
            }
            ASSERT_EQ(canvas.ops.size(), expected.size());
            for (std::size_t i = 0; i < expected.size(); i++) {
                const auto &op = canvas.ops[i];
                ASSERT_EQ(op.kind, "shaded") << i;
                ASSERT_EQ(op.picture, picture) << i;
                ASSERT_EQ(op.rect, expected[i].dest) << i;
                ASSERT_EQ(op.source, expected[i].source) << i;
                for (const auto &[side, grey] : {std::pair{op.color, expected[i].left}, std::pair{op.right, expected[i].right}}) {
                    ASSERT_EQ(std::lround(side.r * 128.0f), grey) << i;
                    ASSERT_EQ(std::lround(side.g * 128.0f), grey) << i;
                    ASSERT_EQ(std::lround(side.b * 128.0f), grey) << i;
                    ASSERT_EQ(std::lround(side.a * 128.0f), 0x41) << i;
                }
            }
        }
    }
}

// The board's marks as shipped, drawn by its icons over a weapon equipped and the empty cells the active items take up, scrolled
// through every height about the board, against retail's own functions with only their draws swapped.
TEST(MenuTree, TheShippedBoardMarksDrawWhatRetailDrew) {
    for (const char *name : {"game.item_mark.json", "game.item_icon.json", "game.mark_equipped.json", "game.mark_reserved.json", "game.board_icons.json"}) {
        ReadShipped(name);
    }
    struct Globals {
        game::PERSONAL_BOARD *board = game::PerBoardPt;
        game::CTexture       *sheet = game::PerBoardTex;
        game::CTexture       *items = game::ItemIcon;
        game::CTexture       *weapons = game::WepIcon;
        ~Globals() {
            game::PerBoardPt = board;
            game::PerBoardTex = sheet;
            game::ItemIcon = items;
            game::WepIcon = weapons;
            game::DeleteMenuTrushMark();
        }
    } globals;
    static const auto save = std::make_unique<game::CSaveData>(); // The board keeps it after the test.
    auto              board = std::make_unique<game::PERSONAL_BOARD>();
    game::CTexture    sheet{};
    sheet.block = -1; // No texture blocks here to reload.
    game::PerBoardTex = &sheet;
    game::ItemIcon = game::WepIcon = nullptr; // The marks alone, without the icons.
    game::CUserStatus &status = *save->GetDngStatus();
    // Nine cells, two of them empty and both taken up by a stack of two in an active slot.
    std::ranges::fill(status.item_pack.item, static_cast<s16>(game::ITEM_BREAD));
    status.item_pack.num = 9;
    status.item_pack.item[1] = status.item_pack.item[8] = -1;
    status.item_pack.quick_item_qty[0] = 2;
    for (auto &weapons : status.chara_weapons) {
        for (auto &weapon : weapons) {
            weapon.item_no = -1;
        }
    }
    status.party_size = 2;
    std::ranges::fill(status.equipped_weapon_slot, static_cast<s8>(3));
    status.equipped_weapon_slot[0] = 7;
    game::InitPersonalBoardMode(&status, board.get(), game::PERSONAL_BOARD_ITEM, game::BOARD_PAGE_ITEM);
    game::SetMenuTrushMark(&status.item_pack);

    constexpr int   kTop = 129;
    constexpr int   kBottom = 289;
    std::vector<RecordingCanvas::Op> expected;
    const auto AddMenuSprite = [&](const game::CRect_i_ &dest, const game::CRect_i_ &source) {
        const auto rect = [](const game::CRect_i_ &r) {
            return Rect2{static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.width), static_cast<float>(r.height)};
        };
        expected.push_back({"texture", rect(dest), rect(source)});
    };
    const auto AddDontSetItemMark = [&](int x, int y, int top, int bottom) {
        if (y < top - 31 || y > bottom - 1) {
            return;
        }

        int position = y;
        int length = 32;
        int source = 0xC0;
        game::MenuTextureClip(position, source, length, top, bottom);
        AddMenuSprite(game::CRect_i_(x, position, 32, length), game::CRect_i_(0x13C, source, 32, length));
    };
    const auto AddNowEquipWeaponMark = [&](int x, int y, int top, int bottom) {
        int position = y;
        int v = 0xC0;
        int length = 0x28;

        game::MenuTextureClip(position, v, length, top, bottom);

        if (position + length < top || bottom <= position) {
            return;
        }

        AddMenuSprite(game::CRect_i_(x, position, 0x28, length), game::CRect_i_(0x114, v, 0x28, length));
    };
    for (int y = kTop - 170; y <= kBottom + 10; y++) {
        for (const int page : {static_cast<int>(game::BOARD_PAGE_ITEM), static_cast<int>(game::BOARD_PAGE_WEAPON)}) {
            SCOPED_TRACE(std::format("page {} at {}", page, y));
            expected.clear();
            if (page == game::BOARD_PAGE_ITEM) {
                AddDontSetItemMark(362 + 1 * 0x28, y, kTop, kBottom);
                AddDontSetItemMark(362 + 3 * 0x28, y + 0x28, kTop, kBottom);
            } else {
                // Each member's ten cells are two rows: the first's seventh, the second's third, and none past the party.
                AddNowEquipWeaponMark(362 + 4 + 2 * 0x28 - 2, y + 0x28 - 4, kTop + 1, kBottom);
                AddNowEquipWeaponMark(362 + 4 + 3 * 0x28 - 2, y + 2 * 0x28 - 4, kTop + 1, kBottom);
            }
            RecordingCanvas canvas;
            {
                const game::ScopedTreeCanvas set(canvas);
                game::DrawMenuTree([&](Control &parent) { game::AddPersonalBoardIcons(parent, page, 30, 362, y, kTop, kBottom, 0x41); });
            }
            ASSERT_EQ(canvas.ops.size(), expected.size());
            for (std::size_t i = 0; i < expected.size(); i++) {
                ExpectPainted(canvas.ops[i], 0x41);
                EXPECT_EQ(canvas.ops[i].picture, GamePicture(&sheet).id);
                EXPECT_EQ(canvas.ops[i].rect, expected[i].rect);
                EXPECT_EQ(canvas.ops[i].source, expected[i].source);
            }
        }
    }
}

// The money board drawn as shipped: its pieces' picture, call and fade, and each digit, over its test of where they stand.
TEST(MenuTree, TheShippedMoneyBoardDrawsWhatRetailDrew) {
    ReadShipped("game.money_board.json");
    RecordingCanvas canvas;
    {
        const game::ScopedTreeCanvas set(canvas);
        game::CommonMoneyBoardDraw(355, 288, 305, 0x41);
    }
    const std::vector<std::pair<Rect2, Rect2>> pieces = {
        {{355, 290, 0x1A, 0x1B},        {0x160, 0xC0, 0x1A, 0x1C}},
        {{355 + 0x1A, 290, 0x2A, 0x1B}, {0x17A, 0xC0, 0x20, 0x1C}},
        {{355 + 0x44, 290, 0x1A, 0x1B}, {0x19A, 0xC0, 0x1A, 0x1C}},
        {{440 - 12, 296, 12, 11},       {5 * 12, 0xDC, 12, 12}   },
        {{440 - 24, 296, 12, 11},       {0, 0xDC, 12, 12}        },
        {{440 - 36, 296, 12, 11},       {3 * 12, 0xDC, 12, 12}   },
    };
    ASSERT_EQ(canvas.ops.size(), pieces.size());
    for (std::size_t i = 0; i < pieces.size(); i++) {
        ExpectPainted(canvas.ops[i], 0x41);
        EXPECT_EQ(canvas.ops[i].picture, MenuPicture("perbrd").id) << i;
        EXPECT_EQ(canvas.ops[i].rect, pieces[i].first) << i;
        EXPECT_EQ(canvas.ops[i].source, pieces[i].second) << i;
    }
}

// The status panels' "23/31" as shipped, for numbers of every length and about the mark where they turn low, against retail's own
// function with only its draws swapped.
TEST(MenuTree, TheShippedNowAndMaxDrawsWhatRetailDrew) {
    ReadShipped("game.now_and_max.json");
    game::CTexture stay{};
    struct Globals {
        game::CTexture *stay = game::StayTex;
        ~Globals() { game::StayTex = stay; }
    } globals;
    game::StayTex = &stay;
    std::vector<RecordingCanvas::Op> expected;
    const auto AddMenuNumber = [&](int number, int x, int y, const game::RECT &digits, int overlap) {
        const int left = x - game::GetNumberKeta(number) * (digits.width - overlap);
        for (int at = x, value = number, count = game::GetNumberKeta(number); count > 0; count--, value /= 10) {
            at -= digits.width - overlap;
            expected.push_back({"texture", Rect2{static_cast<float>(at), static_cast<float>(y), 12, 11},
                                Rect2{static_cast<float>(digits.x + value % 10 * 12), static_cast<float>(digits.y), 12, 12}});
        }
        return left;
    };
    const auto AddMenuSprite = [&](int x, int y, int u, int v) {
        expected.push_back({"texture", Rect2{static_cast<float>(x), static_cast<float>(y), 12, 12}, Rect2{static_cast<float>(u), static_cast<float>(v), 12, 12}});
    };
    const auto retail = [&](const int *values, int x, int y, int color) {
        game::RECT digits = game::NumberSprite[0];

        if (values[0] < 0.3f * values[1]) {
            digits.y += 12;
        }

        const int end = AddMenuNumber(values[1], x, y, digits, color);
        AddMenuSprite(end - 11, y, 0x78, digits.y);
        AddMenuNumber(values[0], end - 11, y, digits, color);
    };
    for (const int max : {1, 9, 10, 31, 90, 99, 100, 200}) {
        for (int now = 0; now <= max; now++) {
            SCOPED_TRACE(std::format("{} of {}", now, max));
            expected.clear();
            const int values[2] = {now, max};
            retail(values, 200, 260, 1);
            RecordingCanvas canvas;
            {
                const game::ScopedTreeCanvas set(canvas);
                game::DrawMenuTree([&](Control &parent) { game::AddStatusNumberNowAndMax(parent, now, max, 200, 260, 0x41); });
            }
            ASSERT_EQ(canvas.ops.size(), expected.size());
            for (std::size_t i = 0; i < expected.size(); i++) {
                ExpectPainted(canvas.ops[i], 0x41);
                ASSERT_EQ(canvas.ops[i].picture, MenuPicture("stayframe").id) << i;
                ASSERT_EQ(canvas.ops[i].rect, expected[i].rect) << i;
                ASSERT_EQ(canvas.ops[i].source, expected[i].source) << i;
            }
        }
    }
}

// The badge of a member's status as shipped, for every ailment, stamina and all of them together, bobbing, against retail's own function with
// only its draw swapped.
TEST(MenuTree, TheShippedStatusBadgeDrawsWhatRetailDrew) {
    ReadShipped("game.status_badge.json");
    const auto      save = std::make_unique<game::CSaveData>();
    game::CTexture  sheet{};
    struct Globals {
        decltype(game::BtlMenuStatusPt) status = game::BtlMenuStatusPt;
        game::CTexture                 *sheet = game::BtStatus;
        ~Globals() {
            game::BtlMenuStatusPt = status;
            game::BtStatus = sheet;
        }
    } globals;
    game::BtlMenuStatusPt = save->GetDngStatus();
    game::BtStatus = &sheet;
    auto &status = *game::BtlMenuStatusPt;
    status.hp[0] = 50;

    std::vector<RecordingCanvas::Op> expected;
    float                            statusCnt = -game::PI;
    const auto                       retail = [&](int x, int y, int chara) {
        int bob_y = static_cast<int>(static_cast<float>(y) + 4.0f * sinf(statusCnt));
        int condition = 0;
        int icon = -1;
        condition = game::BtlMenuStatusPt->GetActiveCharaStatus(chara);

        if (condition & game::AILMENT_GOO) {
            icon = 5;
        }

        if (condition & game::AILMENT_CURSE) {
            icon = 2;
        }

        if (condition & game::AILMENT_POISON) {
            icon = 4;
        }

        if (condition & game::AILMENT_STAMINA) {
            icon = 1;
        }

        if (condition & game::AILMENT_FREEZE) {
            icon = 3;
        }

        if (game::BtlMenuStatusPt->hp[chara] <= 0 || (condition & game::AILMENT_KNOCKED_OUT)) {
            icon = 0;
        }

        if (icon >= 0) {
            int u = icon / 3 * 0x44 + 0x78;
            int v = icon % 3 * 0x24 + 0x14;
            expected.push_back({"texture", Rect2{static_cast<float>(x), static_cast<float>(bob_y), 0x44, 0x23},
                                Rect2{static_cast<float>(u), static_cast<float>(v), 0x44, 0x24}});
        }

        statusCnt += game::PI / 50.0f;

        if (!(statusCnt < game::PI)) {
            statusCnt = -game::PI;
        }
    };
    std::set<float> seen;
    const auto      set_ailment = [&](int ailment) {
        status.hp[0] = ailment < 0 ? 0 : 50;
        status.ailments[0] = std::max(ailment, 0);
        status.ailment_frames[0] = 100;
    };
    for (const int ailment : {0, int{game::AILMENT_KNOCKED_OUT}, int{game::AILMENT_FREEZE}, int{game::AILMENT_STAMINA}, int{game::AILMENT_POISON},
                              int{game::AILMENT_CURSE}, int{game::AILMENT_GOO}, 0x7E, 0x7C, 0x78, 0x70, 0x60, -1, 0}) {
        set_ailment(ailment);
        for (int tick = 0; tick < 23; tick++) {
            SCOPED_TRACE(std::format("ailment {} tick {}", ailment, tick));
            expected.clear();
            retail(168, 200, 0);
            RecordingCanvas canvas;
            {
                const game::ScopedTreeCanvas set(canvas);
                game::CharaStatusMsgDraw(168, 200, 0, 0, 0x41);
            }
            ASSERT_EQ(canvas.ops.size(), expected.size());
            for (std::size_t i = 0; i < expected.size(); i++) {
                ExpectPainted(canvas.ops[i], 0x41);
                EXPECT_EQ(canvas.ops[i].picture, GamePicture(&sheet).id);
                EXPECT_EQ(canvas.ops[i].rect, expected[i].rect);
                EXPECT_EQ(canvas.ops[i].source, expected[i].source);
                seen.insert(expected[i].source.x * 1000.0f + expected[i].source.y);
            }
        }
    }
    EXPECT_EQ(seen.size(), 6u) << "every badge drawn";
}

// The item menu's panel of a party member as shipped, for every member in a party of every size, in and out of Japanese, with gauges of every
// colour, against the function it was drawn with before, word for word.
TEST(MenuTree, TheShippedMemberPanelDrawsWhatRetailDrew) {
    for (const char *name : {"game.now_and_max.json", "game.status_badge.json", "game.member_panel.json"}) {
        ReadShipped(name);
    }
    const auto     save = std::make_unique<game::CSaveData>();
    game::CTexture status_sheet{};
    game::CTexture badge_sheet{};
    game::CTexture stay{};
    struct Globals {
        decltype(game::BtlMenuStatusPt)    status = game::BtlMenuStatusPt;
        game::CTexture                    *chara = game::CharaStatus;
        game::CTexture                    *badge = game::BtStatus;
        game::CTexture                    *stay = game::StayTex;
        std::array<s32, 3>                 blocks = {game::ItemMenuWeaponIconReadBlock, game::BtlMenuReadBlock, game::MenuExtendReadBlock};
        s32                                flag = game::MenuExTextureReadFlag;
        decltype(game::LanguageCode)       language = game::LanguageCode;
        game::ITEM_MENU_MODE_INFO          mode = game::ItemMenuMode;
        game::CTexture                     icons = game::TexManager.textures[3];
        decltype(game::TexManager.texture_max) texture_max = game::TexManager.texture_max;
        ~Globals() {
            game::BtlMenuStatusPt = status;
            game::CharaStatus = chara;
            game::BtStatus = badge;
            game::StayTex = stay;
            game::ItemMenuWeaponIconReadBlock = blocks[0];
            game::BtlMenuReadBlock = blocks[1];
            game::MenuExtendReadBlock = blocks[2];
            game::MenuExTextureReadFlag = flag;
            game::LanguageCode = language;
            game::ItemMenuMode = mode;
            game::TexManager.textures[3] = icons;
            game::TexManager.texture_max = texture_max;
        }
    } globals;
    game::BtlMenuStatusPt = save->GetDngStatus();
    game::CharaStatus = &status_sheet;
    game::BtStatus = &badge_sheet;
    game::StayTex = &stay;
    game::ItemMenuWeaponIconReadBlock = game::BtlMenuReadBlock = game::MenuExtendReadBlock = -1; // No texture blocks here to reload.
    game::TexManager.textures[3] = {};
    std::strcpy(game::TexManager.textures[3].name, "wepicon");
    game::TexManager.texture_max = std::max<decltype(game::TexManager.texture_max)>(game::TexManager.texture_max, 4);
    auto &status = *game::BtlMenuStatusPt;

    GameScreen                       screen("game:member_panel");
    std::vector<RecordingCanvas::Op> expected;
    const auto                       draw = [&](int chara, int alpha) {
        RecordingCanvas before;
        {
            const game::ScopedTreeCanvas set(before);
            game::DrawMenuTree([&](Control &parent) { game::RetailMemberPanel::AddItemMenuCharaStatus(parent, 0x3A, 0xB4, chara, alpha); });
        }
        // The motion's step, the one before the name's, is the caller's now, after the draw.
        std::vector<std::size_t> steps;
        for (std::size_t i = 0; i < before.ops.size(); i++) {
            if (before.ops[i].kind == "rect_box") {
                steps.push_back(i);
            }
        }
        before.ops.erase(before.ops.begin() + static_cast<std::ptrdiff_t>(steps.at(steps.size() - 2)));
        expected = std::move(before.ops);

        screen.Values().Set("position", Vec2{0x3A, 0xB4});
        game::SetMemberPanel(screen.Values(), "", {.panel = {0x3A, 0xB4, 0xFC, 0x86}, .model = {}, .name = {}}, chara, alpha);
        const ScreenStep mark = [](Canvas &canvas, const Color &) { canvas.DrawRectBox({1.0f, 2.0f, 3.0f, 4.0f}, {}); };
        screen.Values().Set("model", mark);
        screen.Values().Set("name", mark);
        RecordingCanvas now;
        {
            const game::ScopedTreeCanvas set(now);
            game::DrawGameScreen(screen);
        }
        return std::move(now.ops);
    };
    std::set<std::array<float, 3>> fills;
    bool                           armed = false;
    const auto                     compare = [&](const std::vector<RecordingCanvas::Op> &ops, int alpha) {
        ASSERT_EQ(ops.size(), expected.size());
        bool hp_fill = true;
        for (std::size_t i = 0; i < ops.size(); i++) {
            SCOPED_TRACE(std::format("piece {}, {}", i, expected[i].kind));
            RecordingCanvas::Op was = expected[i];
            if (was.picture == GamePicture(&status_sheet).id) {
                was.picture = MenuPicture("status").id;
            }
            if (was.picture == GamePicture(&badge_sheet).id) {
                EXPECT_NEAR(ops[i].rect.y, was.rect.y, 4.0f) << "bobbing";
                was.rect.y = ops[i].rect.y;
            }
            armed = armed || was.picture == GamePicture(&game::TexManager.textures[3]).id;
            if (was.kind == "rect_shaded") {
                fills.insert({was.corners.top_left.r, was.corners.top_left.g, was.corners.top_left.b});
                // Retail left the HP's fill at full whatever the panel's alpha; it's only ever drawn at full, and now fades with the rest.
                if (std::exchange(hp_fill, false)) {
                    was.corners = was.corners * Color{1.0f, 1.0f, 1.0f, game::MenuAlpha(alpha)};
                }
            }
            ASSERT_EQ(ops[i].kind, was.kind);
            ASSERT_EQ(ops[i].picture, was.picture);
            ASSERT_EQ(ops[i].rect, was.rect);
            ASSERT_EQ(ops[i].source, was.source);
            ASSERT_EQ(ops[i].color, was.color);
            ASSERT_EQ(ops[i].corners, was.corners);
        }
    };

    struct Gauges {
        int   hp;
        int   max_hp;
        float left;
        int   durability;
        float water;
        float water_max;
        int   defense;
        int   ailment;
    };
    const std::array<Gauges, 9> gauges = {{{50, 50, 30.0f, 30, 30.0f, 30.0f, 5, 0},
                                           {200, 200, 98.5f, 99, 100.0f, 100.0f, 99, 0},
                                           {14, 50, 0.4f, 33, 12.0f, 40.0f, 0, 0},
                                           {15, 50, 9.9f, 33, 25.0f, 45.0f, 12, int{game::AILMENT_POISON}},
                                           {7, 50, 5.0f, 12, 17.0f, 30.0f, 40, 0},
                                           {8, 50, 12.0f, 12, 9.0f, 10.0f, 40, 0},
                                           {0, 0, 1.0f, 1, 0.0f, 5.0f, 1, int{game::AILMENT_POISON}},
                                           {77, 133, 60.2f, 71, 91.0f, 100.0f, 7, 0},
                                           {1, 31, 0.0f, 45, 3.0f, 20.0f, 100, 0}}};
    for (const int language : {int{game::LANG_JAPANESE}, 1, 4}) {
        game::LanguageCode = static_cast<decltype(game::LanguageCode)>(language);
        for (int party = 1; party <= 6; party++) {
            for (int chara = 0; chara < 6; chara++) {
                for (std::size_t g = 0; g < gauges.size(); g++) {
                    SCOPED_TRACE(std::format("language {} party {} member {} gauges {}", language, party, chara, g));
                    const Gauges &at = gauges[g];
                    game::MenuExTextureReadFlag = g % 2 == 0 ? game::MENU_EX_TEX_READY : game::MENU_EX_TEX_UNREAD;
                    status.party_size = static_cast<s8>(party);
                    status.hp[chara] = static_cast<s16>(at.hp);
                    status.max_hp[chara] = static_cast<s16>(at.max_hp);
                    status.water_now[chara] = at.water;
                    status.water_max[chara] = at.water_max;
                    status.defense[chara] = at.defense;
                    status.ailments[chara] = at.ailment;
                    status.ailment_frames[chara] = 100;
                    // One in two from a slot, the other in the hand; the last with no weapon's number, whose icon isn't drawn.
                    const int slot = g % 2 == 0 ? static_cast<int>(g) : -1;
                    status.equipped_weapon_slot[chara] = static_cast<s16>(slot);
                    game::WEAPON_HAVE &weapon = slot < 0 ? game::ItemMenuMode.board.weapon : status.chara_weapons[chara][slot];
                    weapon = {};
                    weapon.item_no = static_cast<s16>(g + 1 == gauges.size() ? -1 : game::ITEM_WEAPON_START + static_cast<int>(g));
                    weapon.durability = static_cast<s16>(at.durability);
                    weapon.durability_f = at.left;
                    weapon.attack = static_cast<s16>(10 * g + 3);
                    const int alpha = g == 4 ? 0x41 : 0x80;
                    compare(draw(chara, alpha), alpha);
                    if (HasFatalFailure()) {
                        return;
                    }
                }
            }
        }
    }
    EXPECT_EQ(fills.size(), 4u) << "HP in its three colours, and the weapon's";
    EXPECT_TRUE(armed) << "a weapon's icon drawn";

    // A member with nothing in hand: the gauge's fill is nothing, not the rectangle nothing over nothing would make.
    status.equipped_weapon_slot[0] = -1;
    game::ItemMenuMode.board.weapon = {};
    game::ItemMenuMode.board.weapon.item_no = -1;
    game::SetMemberPanel(screen.Values(), "", {.panel = {0x3A, 0xB4, 0xFC, 0x86}, .model = {}, .name = {}}, 0, 0x80);
    screen.Values().Set("model", ScreenStep{});
    screen.Values().Set("name", ScreenStep{});
    RecordingCanvas empty;
    {
        const game::ScopedTreeCanvas set(empty);
        game::DrawGameScreen(screen);
    }
    std::vector<float> widths;
    for (const RecordingCanvas::Op &op : empty.ops) {
        EXPECT_NE(op.picture, GamePicture(&game::TexManager.textures[3]).id) << "no weapon's icon";
        if (op.kind == "rect_shaded") {
            widths.push_back(op.rect.w);
        }
    }
    ASSERT_EQ(widths.size(), 2u);
    EXPECT_EQ(widths[1], 0.0f);
    const auto *panel = screen.Tree();
    ASSERT_NE(panel, nullptr);
    const auto *track = panel->Find<Control>("member_panel/durability_track");
    const auto *left = panel->Find<SpriteNumber>("member_panel/durability/numbers/now_and_max/before/now");
    const auto *most = panel->Find<SpriteNumber>("member_panel/durability/numbers/now_and_max/max");
    ASSERT_TRUE(track != nullptr && left != nullptr && most != nullptr);
    EXPECT_EQ(track->GetRect().w, 0.0f);
    EXPECT_EQ(left->number, 0);
    EXPECT_EQ(most->number, 0);
}

// Both drawn, what each drew compared whole, its places to within `slack` pixels.
template <typename Was, typename Now>
void ExpectSameDrawing(Was &&was, Now &&now, std::vector<RecordingCanvas::Op> *drawn = nullptr, float slack = 0.0f) {
    RecordingCanvas before;
    RecordingCanvas after;
    {
        const game::ScopedTreeCanvas set(before);
        was();
    }
    {
        const game::ScopedTreeCanvas set(after);
        now();
    }
    // A picture that isn't there draws nothing, which the canvas is told all the same.
    std::erase_if(before.ops, [](const RecordingCanvas::Op &op) { return op.picture == 0; });
    ASSERT_EQ(after.ops.size(), before.ops.size());
    for (std::size_t i = 0; i < before.ops.size(); i++) {
        SCOPED_TRACE(std::format("piece {}", i));
        ASSERT_EQ(after.ops[i].kind, before.ops[i].kind);
        const std::uint64_t picture = before.ops[i].picture == GamePicture(game::StayTex).id ? MenuPicture("stayframe").id : before.ops[i].picture;
        ASSERT_EQ(after.ops[i].picture == GamePicture(game::StayTex).id ? MenuPicture("stayframe").id : after.ops[i].picture, picture);
        ASSERT_NEAR(after.ops[i].rect.x, before.ops[i].rect.x, slack);
        ASSERT_NEAR(after.ops[i].rect.y, before.ops[i].rect.y, slack);
        ASSERT_EQ(after.ops[i].rect.w, before.ops[i].rect.w);
        ASSERT_EQ(after.ops[i].rect.h, before.ops[i].rect.h);
        ASSERT_EQ(after.ops[i].source, before.ops[i].source);
        ASSERT_EQ(after.ops[i].color, before.ops[i].color);
    }
    if (drawn != nullptr) {
        *drawn = std::move(after.ops);
    }
}

// The cursor as shipped: each of its hands, with and without its shadow, bobbing and at the mouse's pointer; its frame closing in, at both
// sizes; the item it holds, a plain one, an attachment with its number and a sphere with its weapon; and the arrows to where an item may go.
// Each against the functions they were drawn with before, word for word.
TEST(MenuTree, TheShippedCursorDrawsWhatRetailDrew) {
    for (const char *name : {"game.cursor_hand.json", "game.cursor_frame.json", "game.held_item.json", "game.item_targets.json"}) {
        ReadShipped(name);
    }
    const auto     save = std::make_unique<game::CSaveData>();
    const auto     board = std::make_unique<game::PERSONAL_BOARD>();
    game::CTexture items{};
    game::CTexture weapons{};
    game::CTexture badge{};
    struct Globals {
        decltype(game::BtlMenuStatusPt)        status = game::BtlMenuStatusPt;
        game::PERSONAL_BOARD                  *board = game::PerBoardPt;
        game::CTexture                        *item = game::ItemIcon;
        game::CTexture                        *weapon = game::WepIcon;
        game::CTexture                        *badge = game::BtStatus;
        game::CTexture                        *stay = game::StayTex;
        game::CTexture                         sheet = game::TexManager.textures[3];
        decltype(game::TexManager.texture_max) texture_max = game::TexManager.texture_max;
        s32                                    count = game::CursorVibeCnt;
        decltype(game::BtlMenuMode)            mode = game::BtlMenuMode;
        decltype(game::ItemMenuMode.chara)     chara = game::ItemMenuMode.chara;
        ~Globals() {
            ui::MenuPointerShow(nullptr);
            game::BtlMenuStatusPt = status;
            game::PerBoardPt = board;
            game::ItemIcon = item;
            game::WepIcon = weapon;
            game::BtStatus = badge;
            game::StayTex = stay;
            game::TexManager.textures[3] = sheet;
            game::TexManager.texture_max = texture_max;
            game::CursorVibeCnt = count;
            game::BtlMenuMode = mode;
            game::ItemMenuMode.chara = chara;
        }
    } globals;
    game::BtlMenuStatusPt = save->GetDngStatus();
    game::PerBoardPt = board.get();
    game::ItemIcon = &items;
    game::WepIcon = &weapons;
    game::BtStatus = &badge;
    game::TexManager.textures[3] = {};
    std::strcpy(game::TexManager.textures[3].name, "stayframe");
    game::TexManager.texture_max = std::max<decltype(game::TexManager.texture_max)>(game::TexManager.texture_max, 4);
    game::StayTex = &game::TexManager.textures[3];

    // The item held: none of no item.
    const auto hold = [&](int item_no, int roll, int sphere_weapon) {
        *board = {};
        board->held_item.item_no = static_cast<s16>(item_no);
        board->held_attach.item_no = static_cast<s16>(item_no);
        for (auto &status : board->held_attach.status) {
            status = static_cast<std::remove_reference_t<decltype(status)>>(roll);
        }
        board->held_attach.sphere_weapon_no = static_cast<decltype(board->held_attach.sphere_weapon_no)>(sphere_weapon);
    };
    ui::MenuPointer pointer;
    pointer.Open();
    ui::MenuPointerShow(&pointer);
    std::set<std::size_t> held_pieces;
    for (const bool pointing : {false, true}) {
        pointer.pointing = pointing;
        pointer.x = 301.7f;
        pointer.y = 222.2f;
        for (int count = 0; count < 2200; count += pointing ? 13 : 1) {
            SCOPED_TRACE(std::format("count {}, pointer {}", count, pointing));
            game::CursorVibeCnt = count >= 2000 ? 1077800 + count : count;
            for (const int icon_u : {0x40, 0x60, 0x80}) {
                const int shadow = icon_u == 0x80 || count % 7 == 0 ? 0 : 1;
                // Clear of a power of two, across which floats now and then round the hand and its shadow a pixel apart for a tick.
                const int x = 270 + count % 230;
                const int y = 130 + count % 120;
                ExpectSameDrawing([&] { game::DrawMenuTree([&](Control &parent) { game::RetailCursor::AddMenuObjectVibe(parent, x, y, shadow, icon_u); }); },
                                  [&] { game::DrawMenuObjectVibe(x, y, shadow, icon_u); });
            }
            struct Held {
                int item;
                int roll;
                int weapon;
            };
            for (const Held &held : {Held{-1, 0, 0}, Held{game::ITEM_BREAD, 0, 0}, Held{game::ITEM_ATTACH_ATTACK, 3, 0}, Held{game::ITEM_ATTACH_FIRE, 1, 0},
                                     Held{game::ITEM_ATTACH_SYNTHESIS_SPHERE, 0, game::ITEM_WEAPON_START}, Held{game::ITEM_WEAPON_START + 2, 0, 0}}) {
                hold(held.item, held.roll, held.weapon);
                // Near the screen's top too, where retail cut the number before it bobbed; there it also rounded each piece toward zero by
                // itself, a pixel apart at times, where the document's move as one. Only the mouse's hand gets there.
                const bool  top = count % 2 == 0;
                const int   y = top ? count % 24 : 150;
                const float slack = top ? 1.0f : 0.0f;
                std::vector<RecordingCanvas::Op> drawn;
                ExpectSameDrawing([&] { game::RetailCursor::DrawMenuVibeItem(60 + count % 500, y, 2, -0xC, 0x80); },
                                  [&] { game::DrawMenuVibeItem(60 + count % 500, y, 2, -0xC, 0x80); }, &drawn, slack);
                held_pieces.insert(drawn.size());
            }
            if (HasFatalFailure()) {
                return;
            }
        }
    }
    EXPECT_EQ(held_pieces, (std::set<std::size_t>{0, 2, 3})) << "nothing, an item over its shadow, and one with a mark";
    ui::MenuPointerShow(nullptr);

    // The frame, each function counting its own thirty steps: both brought to their start, where its corner is back out.
    const auto left = [](auto &&draw) {
        RecordingCanvas canvas;
        {
            const game::ScopedTreeCanvas set(canvas);
            draw();
        }
        return canvas.ops.empty() ? -1.0f : canvas.ops.front().rect.x;
    };
    const auto was = [](float x, float y, int w, int h, int type, int alpha) {
        game::DrawMenuTree([&](Control &parent) { game::RetailCursor::AddMenuWaku(parent, x, y, w, h, type, game::StayTex, alpha); });
    };
    const auto now = [](float x, float y, int w, int h, int type, int alpha) { game::DrawMenuWaku(x, y, w, h, type, game::StayTex, alpha); };
    const auto restart = [&](auto &&draw) {
        float before = 0.0f;
        for (int i = 0; i < 70; i++) {
            const float at = left([&] { draw(100.0f, 100.0f, 0x60, 0x60, 0, 0x80); });
            if (at < before) {
                return;
            }
            before = at;
        }
        FAIL() << "it never starts again";
    };
    restart(was);
    restart(now);
    for (int step = 0; step < 240; step++) {
        SCOPED_TRACE(std::format("step {}", step));
        const float x = 40.0f + 1.37f * static_cast<float>(step);
        ExpectSameDrawing([&] { was(x, 90.5f, 0x2A + step, 0x22, step % 3 == 0 ? 1 : 0, step % 2 == 0 ? 0x80 : 0x41); },
                          [&] { now(x, 90.5f, 0x2A + step, 0x22, step % 3 == 0 ? 1 : 0, step % 2 == 0 ? 0x80 : 0x41); });
        if (HasFatalFailure()) {
            return;
        }
    }

    // The arrows, half of sixty steps lit: both brought to where they light.
    const auto lights = [&](auto &&draw) {
        bool lit = true;
        for (int i = 0; i < 200; i++) {
            const bool shown = left([&] { draw(game::ITEM_BREAD); }) >= 0.0f;
            if (shown && !lit) {
                return;
            }
            lit = shown;
        }
        FAIL() << "they never light again";
    };
    GameScreen targets("game:item_targets");
    const auto draw_targets = [&](int item) {
        if (game::SetItemTargets(targets.Values(), "", item)) {
            game::DrawGameScreen(targets);
        }
    };
    lights(game::RetailCursor::ItemNaviCursor);
    lights(draw_targets);
    std::set<std::pair<float, float>> lit;
    for (const int mode : {int{game::BATTLE_MENU_MODE_TOWN}, int{game::BATTLE_MENU_MODE_DUNGEON}}) {
        game::BtlMenuMode = static_cast<decltype(game::BtlMenuMode)>(mode);
        for (const int hp : {0, 50}) {
            game::BtlMenuStatusPt->hp[0] = static_cast<s16>(hp);
            game::ItemMenuMode.chara = 0;
            for (int item = game::ITEM_ATTACH_START; item < game::ITEM_WEAPON_START + 4; item++) {
                SCOPED_TRACE(std::format("mode {} hp {} item {}", mode, hp, item));
                // Its whole blink, lit and dark.
                for (int step = 0; step < 60; step++) {
                    std::vector<RecordingCanvas::Op> drawn;
                    ExpectSameDrawing([&] { game::RetailCursor::ItemNaviCursor(item); }, [&] { draw_targets(item); }, &drawn);
                    if (HasFatalFailure()) {
                        return;
                    }
                    for (const RecordingCanvas::Op &op : drawn) {
                        lit.insert({op.rect.x, op.rect.y});
                    }
                }
            }
        }
    }
    EXPECT_EQ(lit, (std::set<std::pair<float, float>>{{260.0f, 172.0f}, {260.0f, 152.0f}, {268.0f, 70.0f}, {268.0f, 50.0f}, {100.0f, 170.0f}, {100.0f, 150.0f}}))
        << "the member's, the active items' and the weapon's, each lit";
}

// The menus' help window and the messages' frame as shipped, at sizes from their corners alone up and at their fades, against the functions
// they were drawn with before, word for word.
TEST(MenuTree, TheShippedWindowsDrawWhatRetailDrew) {
    ReadShipped("game.help_window.json");
    ReadShipped("game.message_frame.json");
    struct Globals {
        game::CTexture                        *stay = game::StayTex;
        game::CTexture                         sheet = game::TexManager.textures[3];
        decltype(game::TexManager.texture_max) texture_max = game::TexManager.texture_max;
        ~Globals() {
            game::StayTex = stay;
            game::TexManager.textures[3] = sheet;
            game::TexManager.texture_max = texture_max;
        }
    } globals;
    game::TexManager.textures[3] = {};
    std::strcpy(game::TexManager.textures[3].name, "stayframe");
    game::TexManager.texture_max = std::max<decltype(game::TexManager.texture_max)>(game::TexManager.texture_max, 4);
    game::CTexture *const stay = &game::TexManager.textures[3];
    game::StayTex = stay;

    std::vector<RecordingCanvas::Op> drawn;
    for (const int alpha : {0x80, 0x41, 1}) {
        for (const float width : {0.0f, 0.9f, 11.4f, 12.7f, 15.6f, 24.03f}) {
            for (const float height : {0.0f, 0.8f, 1.2f, 2.4f, 2.7f, 6.1f}) {
                SCOPED_TRACE(std::format("{} by {}, alpha {}", width, height, alpha));
                // The shorter form works its middle out in tiles of 16 and 22, as MenuHelpWinDraw did.
                ExpectSameDrawing(
                    [&] {
                        game::DrawMenuTree([&](Control &parent) {
                            game::RetailWindows::AddHelpWinPieces(parent, 54, 372, static_cast<int>(width * 16.0f), static_cast<int>(height * 22.0f), alpha, 0, 0,
                                                                  stay);
                        });
                    },
                    [&] { game::MenuHelpWinDraw(54, 372, width, height, alpha); }, &drawn);
                EXPECT_EQ(drawn.size(), (alpha * 100) >> 7 == 0 ? 0u : 9u);
                ExpectSameDrawing(
                    [&] {
                        game::DrawMenuTree([&](Control &parent) {
                            game::RetailWindows::AddHelpWinPieces(parent, 7, 9, static_cast<int>(width * 10.0f), static_cast<int>(height), alpha, 0, 0, stay);
                        });
                    },
                    [&] { game::MenuHelpWinDraw2(7, 9, width * 10.0f, height, alpha); });
                if (HasFatalFailure()) {
                    return;
                }
            }
        }
    }
    for (const int width : {0, 20, 0x20, 0x21, 180, 333}) {
        for (const int height : {0, 10, 0x1C, 0x1D, 72, 131}) {
            SCOPED_TRACE(std::format("{} by {}", width, height));
            ExpectSameDrawing(
                [&] {
                    game::DrawMenuTree([&](Control &parent) { game::RetailWindows::AddMesStayFrame(parent, 100, 80, width, height, 0x80, 0, 0, stay); });
                },
                [&] { game::DrawMenuTree([&](Control &parent) { game::AddMesStayFrame(parent, 100, 80, width, height); }); }, &drawn);
            EXPECT_EQ(drawn.size(), 9u);
            if (HasFatalFailure()) {
                return;
            }
        }
    }
}

// What the party must throw away as shipped, each page's of each number, glowing through its whole step, and nothing where there's nothing, against
// the function it was drawn with before, word for word.
TEST(MenuTree, TheShippedOverflowSlotsDrawWhatRetailDrew) {
    for (const char *name : {"game.item_mark.json", "game.item_icon.json", "game.overflow_slots.json"}) {
        ReadShipped(name);
    }
    const auto     save = std::make_unique<game::CSaveData>();
    game::CTexture status_sheet{};
    game::CTexture items{};
    game::CTexture weapons{};
    struct Globals {
        decltype(game::BtlMenuStatusPt) status = game::BtlMenuStatusPt;
        game::CTexture                 *chara = game::CharaStatus;
        game::CTexture                 *item = game::ItemIcon;
        game::CTexture                 *weapon = game::WepIcon;
        s32                             block = game::ItemMenuWeaponIconReadBlock;
        game::ITEM_MENU_MODE_INFO       mode = game::ItemMenuMode;
        ~Globals() {
            game::BtlMenuStatusPt = status;
            game::CharaStatus = chara;
            game::ItemIcon = item;
            game::WepIcon = weapon;
            game::ItemMenuWeaponIconReadBlock = block;
            game::ItemMenuMode = mode;
        }
    } globals;
    game::BtlMenuStatusPt = save->GetDngStatus();
    game::CharaStatus = &status_sheet;
    game::ItemIcon = &items;
    game::WepIcon = &weapons;
    game::ItemMenuWeaponIconReadBlock = -1; // No texture blocks here to reload.
    auto &status = *game::BtlMenuStatusPt;
    auto *attachments = reinterpret_cast<game::ATTACH_LIST *>(status.consumable_items);
    status.item_pack.num = 70;

    GameScreen screen("game:overflow_slots");
    // Where the old function drew nothing the new one says so, and is left undrawn as the menu leaves it.
    const auto compare = [&](std::size_t &pieces) {
        RecordingCanvas before;
        {
            const game::ScopedTreeCanvas set(before);
            game::DrawMenuTree([](Control &parent) { game::RetailWindows::AddTrushItem(parent); });
        }
        RecordingCanvas after;
        if (game::SetOverflowSlots(screen.Values(), "", {})) {
            screen.Values().Set("message", ScreenStep([](Canvas &canvas, const Color &) { canvas.DrawRectBox({1.0f, 2.0f, 3.0f, 4.0f}, {}); }));
            const game::ScopedTreeCanvas set(after);
            game::DrawGameScreen(screen);
        }
        pieces = after.ops.size();
        ASSERT_EQ(after.ops.size(), before.ops.size());
        for (std::size_t i = 0; i < before.ops.size(); i++) {
            SCOPED_TRACE(std::format("piece {}", i));
            const bool own = before.ops[i].picture == GamePicture(&status_sheet).id;
            ASSERT_EQ(after.ops[i].kind, before.ops[i].kind);
            ASSERT_EQ(after.ops[i].picture, own ? MenuPicture("status").id : before.ops[i].picture);
            ASSERT_EQ(after.ops[i].rect, before.ops[i].rect);
            ASSERT_EQ(after.ops[i].source, before.ops[i].source);
            ASSERT_EQ(after.ops[i].color, before.ops[i].color);
        }
    };
    const std::array<int, 3>                    kItems = {game::ITEM_BREAD, game::ITEM_REPAIR_POWDER, game::ITEM_CHEESE};
    const std::array<std::pair<int, int>, 3>    kAttach = {{{game::ITEM_ATTACH_ATTACK, 3}, {game::ITEM_ATTACH_SYNTHESIS_SPHERE, 0}, {game::ITEM_ATTACH_MAGICAL_POWER, 1}}};
    std::set<std::size_t>                       seen;
    std::size_t                                 pieces = 0;
    for (int count = 0; count <= 3; count++) {
        for (int i = 0; i < 3; i++) {
            status.item_pack.item[status.item_pack.num + i] = static_cast<s16>(i < count ? kItems[static_cast<std::size_t>(i)] : -1);
            attachments[40 + i] = {};
            attachments[40 + i].item_no = static_cast<s16>(i < count ? kAttach[static_cast<std::size_t>(i)].first : -1);
            for (s16 &roll : attachments[40 + i].status) {
                roll = static_cast<s16>(kAttach[static_cast<std::size_t>(i)].second);
            }
            attachments[40 + i].sphere_weapon_no = static_cast<s16>(game::ITEM_WEAPON_START + 1);
        }
        for (auto &row : status.chara_weapons) {
            row[10].item_no = -1;
        }
        status.chara_weapons[2][10].item_no = static_cast<s16>(count > 0 ? game::ITEM_WEAPON_START + 4 : -1);
        status.chara_weapons[2][10].level = 2;
        auto &menu = game::ItemMenuMode;
        menu.overflow_count[0] = static_cast<s16>(count);
        menu.overflow_count[1] = static_cast<s16>(std::min(count, 1));
        menu.overflow_count[2] = static_cast<s16>(count);
        // Each page's bit alone and all of them, and a menu told of them when none is left.
        for (const int pages : {0, 2, 4, 8, 14}) {
            menu.overflow_pages = static_cast<s16>(pages);
            for (const int overflow : {0, 1}) {
                menu.overflow = static_cast<s16>(overflow);
                for (int page = 0; page < 3; page++) {
                    menu.board.page = static_cast<decltype(menu.board.page)>(page);
                    // The glow's whole sixty steps and its start again for each page's fullest, a few for the others.
                    for (int step = 0; step < (count == 3 && pages == 14 ? 62 : 3); step++) {
                        SCOPED_TRACE(std::format("count {} pages {} overflow {} page {} step {}", count, pages, overflow, page, step));
                        compare(pieces);
                        if (HasFatalFailure()) {
                            return;
                        }
                        seen.insert(pieces);
                    }
                }
            }
        }
    }
    EXPECT_TRUE(seen.contains(0)) << "nothing to throw away";
    EXPECT_TRUE(seen.contains(1)) << "another page's: the message alone";
    EXPECT_TRUE(seen.contains(4) && seen.contains(10)) << "one slot with its icon over its shadow, and three";
    EXPECT_TRUE(seen.contains(13)) << "three attachments, each with its number or weapon";
}

// A weapon's sockets as shipped, every weapon's holes empty, in part filled and full, marked or not, on the screen and past its sides; the YES
// and NO plates; the menus' fill; each against the function it was drawn with before, word for word.
TEST(MenuTree, TheShippedQuestionPiecesDrawWhatRetailDrew) {
    for (const char *name : {"game.item_mark.json", "game.weapon_sockets.json", "game.yes_no.json", "game.screen_fill.json"}) {
        ReadShipped(name);
    }
    game::CTexture sockets{};
    game::CTexture badge{};
    game::CTexture weapons{};
    struct Globals {
        game::CTexture *sockets = game::WepStatus;
        game::CTexture *badge = game::BtStatus;
        game::CTexture *weapon = game::WepIcon;
        ~Globals() {
            game::WepStatus = sockets;
            game::BtStatus = badge;
            game::WepIcon = weapon;
        }
    } globals;
    game::WepStatus = &sockets;
    game::BtStatus = &badge;
    game::WepIcon = &weapons;

    const std::array<int, 4> kFitted = {game::ITEM_ATTACH_ATTACK, game::ITEM_ATTACH_FIRE, game::ITEM_ATTACH_SYNTHESIS_SPHERE, game::ITEM_ATTACH_MAGICAL_POWER};
    std::set<std::size_t>    seen;
    bool                     second_kind = false;
    for (int item = game::ITEM_WEAPON_START; item < game::ITEM_WEAPON_START + 130; item++) {
        const game::WEAPON_DATA *data = game::GetWeaponData(item);
        if (data == nullptr) {
            continue;
        }
        for (int hole = 0; hole < 6; hole++) {
            second_kind = second_kind || data->hole[hole] == 2;
        }
        for (int fill = 0; fill < 4; fill++) { // None, every other one, all, and all with one under the attachments' numbers.
            game::WEAPON_HAVE weapon{};
            weapon.item_no = static_cast<s16>(item);
            for (int i = 0; i < 6; i++) {
                const bool fitted = fill >= 2 || (fill == 1 && i % 2 == 0);
                weapon.attach[i].item_no = static_cast<s16>(!fitted ? (i % 2 == 0 ? -1 : 0) : fill == 3 && i == 1 ? 5 : kFitted[static_cast<std::size_t>((i + item) % 4)]);
                weapon.attach[i].sphere_weapon_no = static_cast<s16>(game::ITEM_WEAPON_START + i);
                for (s16 &roll : weapon.attach[i].status) {
                    roll = static_cast<s16>(1 + i % 3);
                }
                weapon.attach_kind[i] = static_cast<std::remove_reference_t<decltype(weapon.attach_kind[i])>>((i + fill) % 4);
            }
            for (const int x : {200, 10, 9, 620, 621, -40}) {
                for (const int alpha : {0x80, 0x41, 0}) {
                    SCOPED_TRACE(std::format("weapon {} fill {} x {} alpha {}", item, fill, x, alpha));
                    std::vector<RecordingCanvas::Op> drawn;
                    ExpectSameDrawing(
                        [&] {
                            game::DrawMenuTree([&](Control &parent) { game::RetailQuestion::AddWepHole(parent, x, 0x5A, &weapon, 1, alpha); });
                            game::DrawMenuTree([&](Control &parent) { game::RetailQuestion::AddWepAttach(parent, x + 0xE, 0x60, &weapon, alpha); });
                        },
                        [&] { game::DrawWeaponSockets(x, 0x5A, &weapon, alpha); }, &drawn);
                    if (HasFatalFailure()) {
                        return;
                    }
                    seen.insert(drawn.size());
                }
            }
        }
    }
    EXPECT_TRUE(second_kind) << "a hole of the second kind, blue and yellow";
    EXPECT_GT(seen.size(), 8u) << "weapons of many numbers of holes, filled and not";

    for (const int alpha : {0x80, 0x33}) {
        ExpectSameDrawing([&] { game::RetailQuestion::DrawDngYesNoDialog(0x114, 0xE6, alpha); },
                          [&] { game::DrawMenuTree([&](Control &parent) { game::AddDngYesNoDialog(parent, 0x114, 0xE6, alpha); }); });
        ExpectSameDrawing([&] { game::RetailQuestion::AllFillBoxForMenu(0, 0, 0, static_cast<unsigned char>(alpha)); },
                          [&] { game::AllFadeForMenu(alpha); });
        ExpectSameDrawing([&] { game::RetailQuestion::AllFillBoxForMenu(12, 200, 255, static_cast<unsigned char>(alpha)); },
                          [&] { game::AllFillBoxForMenu(12, 200, 255, static_cast<unsigned char>(alpha)); });
    }
}

// The item menu's power-up question as shipped, its parts in retail's order at retail's places, at each answer, and the dimmed picture behind the
// menus.
TEST(MenuTree, TheShippedPowerUpQuestionStandsWhereRetailDrewIt) {
    for (const char *name : {"game.item_mark.json", "game.weapon_sockets.json", "game.yes_no.json", "game.cursor_frame.json", "game.cursor_hand.json",
                             "game.powerup_question.json", "game.frame_picture.json"}) {
        ReadShipped(name);
    }
    game::CTexture sockets{};
    game::CTexture badge{};
    game::CTexture stay{};
    struct Globals {
        game::CTexture *sockets = game::WepStatus;
        game::CTexture *badge = game::BtStatus;
        s32             count = game::CursorVibeCnt;
        ~Globals() {
            game::WepStatus = sockets;
            game::BtStatus = badge;
            game::CursorVibeCnt = count;
        }
    } globals;
    game::WepStatus = &sockets;
    game::BtStatus = &badge;
    game::CursorVibeCnt = 0; // Seven pixels to the right, none down.
    ui::MenuPointerShow(nullptr);

    game::WEAPON_HAVE weapon{};
    weapon.item_no = static_cast<s16>(game::ITEM_WEAPON_START + 1);
    const int holes = game::GetWeaponHoleNum(weapon.item_no);
    ASSERT_GT(holes, 0);
    GameScreen screen("game:powerup_question");
    for (const int answer : {0, 1}) {
        SCOPED_TRACE(std::format("answer {}", answer));
        ScreenValues &values = screen.Values();
        values.Set("message", ScreenStep([](Canvas &canvas, const Color &) { canvas.DrawRectBox({1.0f, 2.0f, 3.0f, 4.0f}, {}); }));
        game::SetWeaponSockets(values, "sockets.", 0x13C - (holes * 0x12 + 0xA), 0x5A, &weapon, 0x80, screen.PlaceOf("powerup_question/sockets"));
        game::SetYesNo(values, "answers.");
        game::SetCursorFrame(values, "frame.", 268.0f, static_cast<float>(answer * 0x1C + 0xE0 - 2), 0x60, 0x18, 0, &stay, 0x80);
        game::SetCursorHand(values, "hand.", 0xF2, answer * 0x1C + 0xE0, 0, 0x40);
        RecordingCanvas canvas;
        {
            const game::ScopedTreeCanvas set(canvas);
            game::DrawGameScreen(screen);
        }
        const auto  &ops = canvas.ops;
        const auto   shown = static_cast<std::size_t>(holes) * 2; // An empty hole: its shadow and its face.
        ASSERT_EQ(ops.size(), 1 + shown + 2 + 4 + 1);
        EXPECT_EQ(ops[0].kind, "rect_box") << "the message first";
        EXPECT_EQ(ops[1].rect, (Rect2{0x13C - static_cast<float>(holes) * 0x12 + 1, 0x5A + 2, 0x2A, 0x29})) << "the holes, centred";
        const std::size_t yes = 1 + shown;
        EXPECT_EQ(ops[yes].rect, (Rect2{0x114, 0xE6, 0x60, 0x20}));
        EXPECT_EQ(ops[yes].source, (Rect2{0, 0, 0x60, 0x20}));
        EXPECT_EQ(ops[yes + 1].rect, (Rect2{0x114, 0xE6 + 0x1C, 0x60, 0x20}));
        EXPECT_EQ(ops[yes + 1].source, (Rect2{0, 0x20, 0x60, 0x20}));
        EXPECT_EQ(ops[yes + 2].picture, GamePicture(&stay).id) << "the frame";
        EXPECT_NEAR(ops[yes + 2].rect.x, 268.0f, 6.0f);
        EXPECT_NEAR(ops[yes + 2].rect.y, static_cast<float>(answer * 0x1C + 0xE0 - 2), 6.0f);
        EXPECT_EQ(ops.back().rect, (Rect2{0xF2 + 7, static_cast<float>(answer * 0x1C + 0xE0), 0x20, 0x20})) << "the hand last, without its shadow";
    }

    GameScreen picture("game:frame_picture");
    picture.Values().Set("colour", game::MenuGrey(0x40, 0x33));
    RecordingCanvas canvas;
    {
        const game::ScopedTreeCanvas set(canvas);
        game::DrawGameScreen(picture);
    }
    ASSERT_EQ(canvas.ops.size(), 1u);
    EXPECT_EQ(canvas.ops[0].kind, "coloured");
    EXPECT_EQ(canvas.ops[0].picture, MenuPicture("frame_image").id);
    EXPECT_EQ(canvas.ops[0].rect, (Rect2{0, 0, 640, 480}));
    EXPECT_EQ(canvas.ops[0].source, (Rect2{0, 0, 640, 480}));
    EXPECT_EQ(canvas.ops[0].color, game::MenuGrey(0x40, 0x33));
}

// The whole item board as shipped, one scene: each page of the item menu's, the shops' and the weapon menu's, its cells full and empty, icons
// numbered, weapons equipped, cells taken up, over its room, scrolled slowly from end to end, against the functions it was drawn with before,
// word for word.
TEST(MenuTree, TheShippedItemBoardDrawsWhatRetailDrew) {
    for (const char *name : {"game.item_mark.json", "game.item_icon.json", "game.mark_equipped.json", "game.mark_reserved.json", "game.board_cells.json",
                             "game.board_tabs.json", "game.board_frame.json", "game.board_scroll_bar.json", "game.board_count.json", "game.board_icons.json",
                             "game.item_board.json"}) {
        ReadShipped(name);
    }
    game::CTexture sheet{};
    game::CTexture items{};
    struct Globals {
        game::PERSONAL_BOARD                  *board = game::PerBoardPt;
        game::CTexture                        *sheet = game::PerBoardTex;
        game::CTexture                        *items = game::ItemIcon;
        game::CTexture                        *weapons = game::WepIcon;
        decltype(game::SaveData)               save = game::SaveData;
        s32                                    block = game::ItemMenuWeaponIconReadBlock;
        s32                                    shadow = game::MenuShadowReadBlock;
        game::CTexture                         icons = game::TexManager.textures[3];
        decltype(game::TexManager.texture_max) texture_max = game::TexManager.texture_max;
        ~Globals() {
            game::PerBoardPt = board;
            game::PerBoardTex = sheet;
            game::ItemIcon = items;
            game::WepIcon = weapons;
            game::SaveData = save;
            game::ItemMenuWeaponIconReadBlock = block;
            game::MenuShadowReadBlock = shadow;
            game::TexManager.textures[3] = icons;
            game::TexManager.texture_max = texture_max;
            game::DeleteMenuTrushMark();
        }
    } globals;
    static const auto save = std::make_unique<game::CSaveData>(); // The board keeps it after the test.
    auto              board = std::make_unique<game::PERSONAL_BOARD>();
    sheet.block = -1; // No texture blocks here to reload.
    game::PerBoardTex = &sheet;
    game::ItemIcon = &items;
    game::ItemMenuWeaponIconReadBlock = game::MenuShadowReadBlock = -1;
    game::TexManager.textures[3] = {};
    game::TexManager.textures[3].block = -1;
    std::strcpy(game::TexManager.textures[3].name, "wepicon");
    game::TexManager.texture_max = std::max<decltype(game::TexManager.texture_max)>(game::TexManager.texture_max, 4);

    game::SaveData = save.get();
    game::CUserStatus &status = *save->GetDngStatus();
    game::RetailBoard::PerBoardStatusPt = &status;
    auto *attachments = reinterpret_cast<game::ATTACH_LIST *>(status.consumable_items);
    for (int i = 0; i < 103; i++) {
        status.item_pack.item[i] = static_cast<s16>(i % 7 == 3 || i > 60 ? -1 : game::ITEM_BREAD + i % 5);
    }
    status.item_pack.num = 68; // Not whole rows of five.
    status.item_pack.quick_item_qty[0] = 3;
    const std::array<int, 4> kAttach = {game::ITEM_ATTACH_ATTACK, game::ITEM_ATTACH_FIRE, game::ITEM_ATTACH_SYNTHESIS_SPHERE, game::ITEM_ATTACH_MAGICAL_POWER};
    for (int i = 0; i < 43; i++) {
        attachments[i] = {};
        attachments[i].item_no = static_cast<s16>(i % 6 == 5 || i > 36 ? -1 : kAttach[static_cast<std::size_t>(i % 4)]);
        attachments[i].sphere_weapon_no = static_cast<s16>(game::ITEM_WEAPON_START + i);
        for (s16 &roll : attachments[i].status) {
            roll = static_cast<s16>(1 + i % 3);
        }
    }
    for (int member = 0; member < 6; member++) {
        for (int i = 0; i < 11; i++) {
            status.chara_weapons[member][i].item_no = static_cast<s16>(i < 10 - member ? game::ITEM_WEAPON_START + member * 10 + i : -1);
        }
        status.equipped_weapon_slot[member] = static_cast<s8>(member == 2 ? -1 : (member * 3) % 10);
    }
    status.party_size = 4;

    std::vector<RecordingCanvas::Op> drawn;
    std::size_t                      most = 0;
    // The pack's room: none, less than the board shows, not whole rows of five, and whole ones.
    for (const int room : {0, 1, 13, 68, 70}) {
        status.item_pack.num = static_cast<s16>(room);
        // The storage's board stands twelve rows lower.
        const int place_y = room == 13 ? 0x84 : 0x78;
        for (const int kind : {int{game::PERSONAL_BOARD_ITEM}, int{game::PERSONAL_BOARD_WEAPON_ATTACH}}) {
            for (const int page : {int{game::BOARD_PAGE_ITEM}, int{game::BOARD_PAGE_WEAPON}, int{game::BOARD_PAGE_ATTACH}}) {
                if (page != game::BOARD_PAGE_ITEM && room != 13 && room != 68) {
                    continue;
                }
                game::InitPersonalBoardMode(&status, board.get(), kind, page);
                board->page = page;
                for (const bool marked : {false, true}) {
                    if (marked) {
                        game::SetMenuTrushMark(&status.item_pack);
                        game::RetailBoard::SetMenuTrushMark(&status.item_pack);
                    } else {
                        game::DeleteMenuTrushMark();
                        std::ranges::fill(game::RetailBoard::MenuTrushMark, static_cast<s8>(0));
                    }
                    // From the top to the last rows and back, easing through every place between.
                    const int last = (page == game::BOARD_PAGE_ITEM ? 14 : page == game::BOARD_PAGE_WEAPON ? 12 : 8) - 4;
                    for (const int row : {0, 1, last, last / 2, 0}) {
                        board->top_row = row;
                        for (int tick = 0; tick < 24; tick++) {
                            SCOPED_TRACE(std::format("kind {} page {} marked {} row {} tick {}", kind, page, marked, row, tick));
                            const int   alpha = tick % 5 == 4 ? 0x41 : 0x80;
                            const float y = board->y;
                            const float scroll = board->scroll;
                            game::CTexture *const weapons_before = game::WepIcon = &items;
                            ExpectSameDrawing([&] { game::RetailBoard::DrawPersonalBoard(0x154, place_y, page, alpha, 0); },
                                              [&] {
                                                  const float eased_y = std::exchange(board->y, y);
                                                  const float     eased_scroll = std::exchange(board->scroll, scroll);
                                                  game::CTexture *chosen = std::exchange(game::WepIcon, weapons_before);
                                                  game::DrawPersonalBoard(0x154, place_y, page, alpha, 0);
                                                  EXPECT_EQ(board->y, eased_y);
                                                  EXPECT_EQ(board->scroll, eased_scroll);
                                                  EXPECT_EQ(game::WepIcon, chosen) << "the weapons' sheet chosen as it's drawn";
                                              },
                                              &drawn);
                            if (HasFatalFailure()) {
                                return;
                            }
                            most = std::max(most, drawn.size());
                        }
                    }
                }
            }
        }
    }
    EXPECT_GT(most, 60u) << "a board full of icons";
    status.item_pack.num = 68;

    // The shops', its cells a pixel over and scrolled by the shop.
    game::InitPersonalBoardMode(&status, board.get(), game::PERSONAL_BOARD_ITEM, game::BOARD_PAGE_WEAPON);
    for (int y = -700; y <= 340; y += 3) { // Scrolled off above and below too.
        SCOPED_TRACE(std::format("row at {}", y));
        const float scroll = board->scroll;
        ExpectSameDrawing(
            [&] {
                game::DrawMenuTree([&](Control &parent) {
                    game::AddPersonalBoardCells(parent, 2, 0x168, y, 0x81, 0x121, &sheet, 0x80);
                    game::RetailBoard::AddCommonIcons(parent, game::BOARD_PAGE_WEAPON, 60, 0x16A, y + 6, 0x81, 0x121, 0x80);
                    game::RetailBoard::AddBoardOptions(parent, game::BOARD_PAGE_WEAPON, 60, 0x154, 0x78, &sheet, 0x80);
                });
            },
            [&] {
                board->scroll = scroll;
                game::DrawItemBoard(0x154, 0x78, 0x168, y, game::BOARD_PAGE_WEAPON, 0x80);
            });
        if (HasFatalFailure()) {
            return;
        }
    }
}

// The item menu as shipped, one scene: every part it's made of at the place retail drew it, in retail's order, as the game's code asks for them.
TEST(MenuTree, TheShippedItemMenuPlacesItsPartsWhereRetailDrewThem) {
    for (const char *name : {"game.item_mark.json",   "game.item_icon.json",        "game.active_items.json",   "game.mark_equipped.json",    "game.mark_reserved.json",
                             "game.board_cells.json", "game.board_icons.json",      "game.board_tabs.json",     "game.board_frame.json",      "game.board_scroll_bar.json",
                             "game.board_count.json", "game.item_board.json",       "game.trash_can.json",      "game.money_board.json",      "game.overflow_slots.json",
                             "game.now_and_max.json", "game.status_badge.json",     "game.member_panel.json",   "game.page_arrows.json",      "game.help_window.json",
                             "game.item_targets.json", "game.held_item.json",       "game.weapon_sockets.json", "game.yes_no.json",           "game.cursor_frame.json",
                             "game.cursor_hand.json", "game.powerup_question.json", "game.item_menu.json"}) {
        ReadShipped(name);
    }
    GameScreen screen("game:item_menu");
    const std::array<std::pair<const char *, Vec2>, 15> kParts = {{{"active_items", {0x3A, 0x4A}},
                                                                   {"board", {0x154, 0x78}},
                                                                   {"trash_can", {0x232, 0x10C}},
                                                                   {"money", {0x163, 0x120}},
                                                                   {"overflow", {0, 0}},
                                                                   {"member", {0x3A, 0xB4}},
                                                                   {"member_arrows", {0x32, 0x9C}},
                                                                   {"board_arrows", {0x146, 0x2A}},
                                                                   {"help", {0x36, 0x174}},
                                                                   {"debug_items", {0, 0}},
                                                                   {"targets", {0, 0}},
                                                                   {"held_item", {0, 0}},
                                                                   {"fade", {0, 0}},
                                                                   {"question", {0, 0}},
                                                                   {"cursor", {0, 0}}}};
    for (const auto &[name, at] : kParts) {
        const Rect2 place = screen.PlaceOf(std::string("item_menu/") + name);
        EXPECT_EQ((Vec2{place.x, place.y}), at) << name << ", before it's ever drawn";
    }
    EXPECT_EQ(screen.PlaceOf("item_menu/nothing"), Rect2{});

    // What the cursor frames, as retail's table of its places and the frame it drew from them had it, and where the mouse finds things.
    const auto place = [&](const std::string &path) { return screen.PlaceOf("item_menu/" + path); };
    const auto framed = [](float x, float y) { return Rect2{x + 0x17, y - 2, 0x2A, 0x22}; };
    for (int i = 0; i < 3; i++) {
        EXPECT_EQ(place(std::format("active_items/active_items/cursors/{}/cursor", i)), framed(static_cast<float>((i << 6) + 0x3E), 0x68)) << i;
        EXPECT_EQ(place(std::format("overflow/overflow_slots/cursors/{}/cursor", i)), framed(0x11A, static_cast<float>(i * 0x2C + 0x7E))) << i;
        EXPECT_EQ(place(std::format("board/item_board/tabs/board_tabs/areas/{}/area", i)), (Rect2{static_cast<float>(0x154 + 0xE + i * 0x44), 72, 0x44, 48})) << i;
        // Where an icon flies to.
        const Rect2 slot = place(std::format("active_items/active_items/slots/{}/slot", i));
        EXPECT_EQ((Vec2{slot.x, slot.y}), (Vec2{static_cast<float>(92 + 64 * i), 105})) << i;
    }
    EXPECT_EQ(place("member/member_panel/weapon_cursor"), framed(0x2D, 0xBF));
    EXPECT_EQ(place("member/member_panel/defense_cursor"), framed(0x59, 0xBF));
    EXPECT_EQ(place("member/member_panel/member_cursor"), (Rect2{0xB2 + 0xE, 0xE2 - 0x26, 0x68, 0x68}));
    EXPECT_EQ(place("trash_can/trash_can/cursor"), framed(0x216, 0x110));
    EXPECT_EQ(place("trash_can/trash_can/area"), (Rect2{557, 270, 44, 34})) << "the mouse's, a little wider";
    EXPECT_EQ(place("board/item_board/cell_cursor"), framed(0x148, 0x7C));
    EXPECT_EQ(place("board/item_board/cell_area"), (Rect2{355, 124, 200, 160}));
    EXPECT_EQ(place("board/item_board/scroll_bar/board_scroll_bar/up_area"), (Rect2{566, 124, 22, 18}));
    EXPECT_EQ(place("board/item_board/scroll_bar/board_scroll_bar/travel_area"), (Rect2{566, 142, 22, 112}));
    EXPECT_EQ(place("board/item_board/scroll_bar/board_scroll_bar/down_area"), (Rect2{566, 254, 22, 18}));
    EXPECT_EQ(place("member_arrows"), (Rect2{50, 156, 258, 24}));
    EXPECT_EQ(place("board_arrows"), (Rect2{326, 42, 256, 24}));
    for (const int answer : {0, 1}) {
        const std::string name = answer == 0 ? "yes" : "no";
        const float       y = static_cast<float>(answer * 0x1C + 0xE0);
        EXPECT_EQ(place("question/powerup_question/answers/yes_no/" + name + "_cursor"), (Rect2{268, y - 2, 0x60, 0x18})) << name;
        EXPECT_EQ(place("question/powerup_question/answers/yes_no/" + name), (Rect2{0x114, static_cast<float>(0xE6 + answer * 0x1C), 0x60, 0x20})) << name;
    }
    // The messages' text, the member's name, and what their model is cut to, which retail gave in field rows.
    const auto corner = [&](const std::string &path) {
        const Rect2 at = place(path);
        return Vec2{at.x, at.y};
    };
    EXPECT_EQ(corner("help/message"), (Vec2{0x4A, 0x178}));
    EXPECT_EQ(corner("overflow/overflow_slots/message"), (Vec2{0x34, 0x152}));
    EXPECT_EQ(corner("question/powerup_question/message"), (Vec2{0xE2, 0x92}));
    EXPECT_EQ(corner("question/powerup_question/sockets"), (Vec2{0x13C, 0x5A}));
    EXPECT_EQ(corner("member/member_panel/name"), (Vec2{0x3A + 0x5A, 0xB4 - 0x12}));
    EXPECT_EQ(place("member/member_panel/member/model"), (Rect2{0x3A + 0x82, 0x5D * 2, 0x76, 0x3F * 2}));

    // As retail drew them, one over another; the icons flying to the active items, repeated, between the overflow's and the member's.
    Control *menu = screen.Tree()->Find<Control>("item_menu");
    ASSERT_NE(menu, nullptr);
    std::vector<std::string> order;
    for (std::size_t i = 0; i < menu->ChildCount(); i++) {
        order.push_back(menu->Child(i).Name());
    }
    const std::vector<std::string> expected = {"active_items", "board",  "trash_can", "money",       "overflow", "flying",    "member", "member_arrows",
                                               "board_arrows", "help",   "debug_items", "targets",   "held_item", "fade",     "question", "cursor"};
    EXPECT_EQ(order, expected);

    // A part moved by a value is found where that puts it, once the screen is kept to it.
    screen.Values().Set("held.position", Vec2{120.0f, 90.0f});
    ASSERT_TRUE(screen.Update());
    EXPECT_EQ(screen.PlaceOf("item_menu/held_item/held_item").x, 120.0f);
    EXPECT_EQ(screen.PlaceOf("item_menu/held_item/held_item").y, 90.0f);
}

// A weapon's pieces in the weapon menu as shipped: its gauges, values, abilities, stars, the mark of an empty place and its board's three pages,
// for every weapon, worn and whole, plain and fitted, at its most and not, beside a build-up and not, fading, against the functions they were drawn
// with before, word for word.
TEST(MenuTree, TheShippedWeaponPiecesDrawWhatRetailDrew) {
    const std::array<const char *, 9> kScenes = {"game.weapon_gauges.json",      "game.weapon_values.json",       "game.weapon_options.json", "game.weapon_stars.json",
                                                  "game.weapon_empty.json",       "game.weapon_page_status.json",  "game.weapon_page_element.json",
                                                  "game.weapon_page_monster.json", "game.weapon_board.json"};
    for (const char *name : kScenes) {
        ReadShipped(name);
    }
    game::CTexture sheet{};
    game::CTexture faces{};
    struct Globals {
        game::CTexture                        *sheet = game::WepStatus;
        game::CTexture                        *faces = game::MenuCharaFace;
        s32                                    block = game::BtlMenuReadBlock;
        s32                                    ext = game::BtlMenuExtBlock;
        decltype(game::WepMenu)                menu = game::WepMenu;
        game::CTexture                         first = game::TexManager.textures[3];
        game::CTexture                         second = game::TexManager.textures[4];
        decltype(game::TexManager.texture_max) texture_max = game::TexManager.texture_max;
        ~Globals() {
            game::WepStatus = sheet;
            game::MenuCharaFace = faces;
            game::BtlMenuReadBlock = block;
            game::BtlMenuExtBlock = ext;
            game::WepMenu = menu;
            game::TexManager.textures[3] = first;
            game::TexManager.textures[4] = second;
            game::TexManager.texture_max = texture_max;
        }
    } globals;
    game::WepStatus = &sheet;
    game::MenuCharaFace = &faces;
    game::BtlMenuReadBlock = game::BtlMenuExtBlock = -1; // No texture blocks here to reload.
    for (const auto &[index, name] : {std::pair{3, "wepstatus"}, std::pair{4, "charaface"}}) {
        game::TexManager.textures[index] = {};
        game::TexManager.textures[index].block = -1;
        std::strcpy(game::TexManager.textures[index].name, name);
    }
    game::TexManager.texture_max = std::max<decltype(game::TexManager.texture_max)>(game::TexManager.texture_max, 5);
    const std::uint64_t wepstatus = GamePicture(&game::TexManager.textures[3]).id;
    const std::uint64_t charaface = GamePicture(&game::TexManager.textures[4]).id;

    GameScreen gauges("game:weapon_gauges");
    GameScreen stats("game:weapon_values");
    GameScreen options("game:weapon_options");
    GameScreen stars("game:weapon_stars");
    GameScreen empty("game:weapon_empty");
    GameScreen board("game:weapon_board");
    const auto at = [](GameScreen &screen, int x, int y) -> ScreenValues & {
        screen.Values().Set("position", Vec2{static_cast<float>(x), static_cast<float>(y)});
        return screen.Values();
    };
    // As ExpectSameDrawing, a picture the document names taken for the one the function found by that name, and the colours of fills compared.
    int        most = 0;
    int        raised = 0;
    const auto same = [&](auto &&was, auto &&now) {
        RecordingCanvas before;
        RecordingCanvas after;
        {
            const game::ScopedTreeCanvas set(before);
            was();
        }
        {
            const game::ScopedTreeCanvas set(after);
            now();
        }
        ASSERT_EQ(after.ops.size(), before.ops.size());
        for (std::size_t i = 0; i < before.ops.size(); i++) {
            SCOPED_TRACE(std::format("piece {}", i));
            const RecordingCanvas::Op &a = after.ops[i];
            const RecordingCanvas::Op &b = before.ops[i];
            raised += b.color.r > 1.5f && b.color.g == 0.0f ? 1 : 0;
            most += b.source == Rect2{0xF8, 0x158, 0x1E, 0xA} ? 1 : 0;
            ASSERT_EQ(a.kind, b.kind);
            ASSERT_EQ(a.picture, b.picture == wepstatus ? MenuPicture("wepstatus").id : b.picture == charaface ? MenuPicture("charaface").id : b.picture);
            ASSERT_EQ(a.rect, b.rect);
            ASSERT_EQ(a.source, b.source);
            ASSERT_EQ(a.color, b.color);
            ASSERT_EQ(a.corners, b.corners);
        }
    };

    for (int item = game::ITEM_WEAPON_START; item < game::ITEM_WEAPON_START + 130; item++) {
        const game::WEAPON_DATA *data = game::GetWeaponData(item);
        if (data == nullptr || data->durability <= 0) {
            continue;
        }
        for (int state = 0; state < 6; state++) {
            game::WEAPON_HAVE weapon{};
            weapon.item_no = static_cast<s16>(item);
            weapon.level = static_cast<s16>(state * 3);
            weapon.durability = static_cast<s16>(std::min(data->durability + state * 11, 99));
            weapon.durability_f = std::array<float, 6>{static_cast<float>(weapon.durability), 0.4f, 1.0f, 12.5f, 0.0f, 33.2f}[static_cast<std::size_t>(state)];
            weapon.durability_f = std::min(weapon.durability_f, static_cast<float>(weapon.durability));
            weapon.experience = static_cast<s16>(state == 5 ? game::GetWeaponMaxExp(&weapon) : state * 7);
            weapon.attack = static_cast<s16>(state == 4 ? data->attack_max : data->attack + state);
            weapon.endurance = static_cast<s16>(state == 4 ? 99 : 20 + state * 9);
            weapon.speed = static_cast<s16>(30 + state * 13);
            weapon.magic = static_cast<s16>(state == 3 ? data->magic_max + 5 : data->magic);
            weapon.best_elem = static_cast<decltype(weapon.best_elem)>(state);
            for (int i = 0; i < 5; i++) {
                weapon.elem[i] = static_cast<std::remove_reference_t<decltype(weapon.elem[i])>>(state == 4 ? 99 : (i * 17 + state * 5) % 100);
            }
            for (int i = 0; i < 10; i++) {
                weapon.vs_monster[i] = static_cast<std::remove_reference_t<decltype(weapon.vs_monster[i])>>(state == 4 ? 99 : (i * 23 + state * 7) % 100);
            }
            for (int i = 0; i < 6; i++) {
                weapon.attach[i].item_no = static_cast<s16>(state % 2 == 0 ? -1 : game::ITEM_ATTACH_ATTACK + i % 4);
                weapon.attach[i].sphere_flags = static_cast<s16>(state == 5 ? 1 << (i + 4) : 0);
                for (s16 &roll : weapon.attach[i].status) {
                    roll = static_cast<s16>(state % 2 == 0 ? 0 : i + 1);
                }
                for (auto &roll : weapon.attach[i].elem) {
                    roll = static_cast<std::remove_reference_t<decltype(roll)>>(state % 2 == 0 ? 0 : 2);
                }
            }
            weapon.flags = static_cast<decltype(weapon.flags)>(std::array<int, 6>{0, 0x2AAA, 0x3FFE, 0x300, 0x1554, 2}[static_cast<std::size_t>(state)]);
            weapon.synthesis_count = static_cast<decltype(weapon.synthesis_count)>(std::array<int, 6>{0, 1, 9, 10, 37, 60}[static_cast<std::size_t>(state)]);

            for (const int alpha : {0x80, 0x33}) {
                SCOPED_TRACE(std::format("weapon {} state {} alpha {}", item, state, alpha));
                // At the card's own row: retail put the grey box behind WHp at an even one, a row up from there.
                same([&] { game::RetailWeapon::DrawWepStatus(100, 262, &weapon, state % 2, alpha); },
                     [&] {
                         game::SetWeaponGauges(at(gauges, 100, 262), "", &weapon, state % 2 != 0, alpha);
                         game::DrawGameScreen(gauges);
                     });
                same([&] { game::RetailWeapon::DrawWepVolumeDisplay(100, 180, &weapon, alpha); },
                     [&] {
                         ASSERT_TRUE(game::SetWeaponValues(at(stats, 100, 180), "", &weapon, alpha));
                         game::DrawGameScreen(stats);
                     });
                same([&] { game::RetailWeapon::WeaponOptionStatusDraw(&weapon, 180, 142, alpha); },
                     [&] {
                         game::SetWeaponOptions(at(options, 180, 142), "", &weapon, alpha);
                         game::DrawGameScreen(options);
                     });
                same([&] { game::RetailWeapon::WeaponStarDraw(104, 220, &weapon, alpha); },
                     [&] {
                         game::SetWeaponStars(at(stars, 104, 220), "", &weapon, alpha);
                         game::DrawGameScreen(stars);
                     });
                for (const int page : {int{game::WEP_TAG_STATUS}, int{game::WEP_TAG_ELEMENT}, int{game::WEP_TAG_VS_MONSTER}}) {
                    game::WepMenu.tag_page = static_cast<decltype(game::WepMenu.tag_page)>(page);
                    for (const int build : {0, 1}) {
                        game::WepMenu.mode = static_cast<decltype(game::WepMenu.mode)>(build == 0 && state == 2 ? game::WEP_MENU_ELEMENT : game::WEP_MENU_LIST);
                        const int target = game::ITEM_WEAPON_START + (item - game::ITEM_WEAPON_START + 1) % 10;
                        SCOPED_TRACE(std::format("page {} build {}", page, build));
                        same([&] { game::RetailWeapon::DrawWeaponTagBoardPort(88, 240, &weapon, build, target, alpha); },
                             [&] {
                                 game::SetWeaponBoard(at(board, 88, 240), "", &weapon, build, target, alpha);
                                 game::DrawGameScreen(board);
                             });
                    }
                }
                if (HasFatalFailure()) {
                    return;
                }
            }
        }
    }
    EXPECT_GT(most, 0) << "a value at its most";
    EXPECT_GT(raised, 0) << "a value a build-up would raise";
    same([&] { game::RetailWeapon::DrawMenuNothing(96, 0x82, 0xB4, 0x96, const_cast<char *>("wepstatus"), 0, 0x33); },
         [&] {
             at(empty, 96, 0x82).Set("alpha", static_cast<double>(game::MenuAlpha(0x33)));
             game::DrawGameScreen(empty);
         });
}

// A weapon's card as shipped: each part at the place retail drew it from the card's left edge, in its order, the board's and the list's own after
// the weapon.
TEST(MenuTree, TheShippedWeaponCardPlacesItsPartsWhereRetailDrewThem) {
    for (const char *name : {"game.item_mark.json", "game.weapon_gauges.json", "game.weapon_values.json", "game.weapon_options.json", "game.weapon_stars.json",
                             "game.weapon_sockets.json", "game.weapon_empty.json", "game.page_arrows.json", "game.weapon_page_status.json",
                             "game.weapon_page_element.json", "game.weapon_page_monster.json", "game.weapon_board.json", "game.weapon_card.json"}) {
        ReadShipped(name);
    }
    GameScreen    screen("game:weapon_card");
    constexpr int y = 0xA0; // Where retail's list had its weapons.
    const auto    corner = [&](const std::string &path) {
        const Rect2 at = screen.PlaceOf("weapon_card/" + path);
        return Vec2{at.x, at.y};
    };
    EXPECT_EQ(screen.PlaceOf("weapon_card/shadow"), (Rect2{0x24, 0x96, 0x64, 0x63}));
    EXPECT_EQ(corner("weapon/summary/gauges"), (Vec2{2, y + 0x66}));
    EXPECT_EQ(corner("weapon/summary/values"), (Vec2{0, y + 0x14}));
    EXPECT_EQ(screen.PlaceOf("weapon_card/weapon/plate"), (Rect2{-0x11, y - 0x31, 0xCC, 0x1F}));
    EXPECT_EQ(screen.PlaceOf("weapon_card/weapon/equipped"), (Rect2{10, y - 0x15, 0x40, 0x17}));
    EXPECT_EQ(corner("weapon/stars"), (Vec2{4, y + 0x3C}));
    EXPECT_EQ(corner("weapon/options_beside"), (Vec2{0x50, y - 0x12}));
    EXPECT_EQ(corner("weapon/sockets"), (Vec2{0, 0}));
    EXPECT_EQ(corner("nothing"), (Vec2{-4, 0x82}));
    EXPECT_EQ(corner("arrows"), (Vec2{-0x1C, 0xE6}));
    EXPECT_EQ(corner("board"), (Vec2{-0xC, 0xF0}));
    EXPECT_EQ(corner("options"), (Vec2{0x50, 0x8E}));
    const auto names = [&](const std::string &path) {
        std::vector<std::string> order;
        const auto              *control = screen.Tree()->Find<Control>(path);
        for (std::size_t i = 0; control != nullptr && i < control->ChildCount(); i++) {
            order.push_back(control->Child(i).Name());
        }
        return order;
    };
    EXPECT_EQ(names("weapon_card"), (std::vector<std::string>{"shadow", "weapon", "nothing", "arrows", "board", "options"}));
    EXPECT_EQ(names("weapon_card/weapon"), (std::vector<std::string>{"model", "summary", "plate", "equipped", "stars", "options_beside", "sockets"}));
    EXPECT_EQ(names("weapon_card/weapon/summary"), (std::vector<std::string>{"gauges", "values"}));
}

// The weapon menu as shipped, one scene: its parts where retail and the port's own plates stood, in the order they were drawn, and everything its
// cursor frames and its mouse finds, as the menu's code had them in tables of its own.
TEST(MenuTree, TheShippedWeaponMenuPlacesItsPartsWhereTheyWere) {
    const std::filesystem::path scenes = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() / "gameplay/ui/scenes";
    // Every one of them, in the order each needs the ones it's made of.
    std::vector<std::string> left;
    for (const auto &entry : std::filesystem::directory_iterator(scenes)) {
        left.push_back(entry.path().filename().string());
    }
    for (std::size_t tries = 0; !left.empty() && tries < 20; tries++) {
        std::erase_if(left, [](const std::string &name) {
            try {
                ReadShipped(name.c_str());
                return true;
            } catch (const std::exception &) {
                return false; // A part it names isn't read yet.
            }
        });
    }
    EXPECT_TRUE(left.empty()) << left.front();

    GameScreen screen("game:weapon_menu");
    const auto place = [&](const std::string &path) { return screen.PlaceOf("weapon_menu/" + path); };
    const auto corner = [&](const std::string &path) {
        const Rect2 at = place(path);
        return Vec2{at.x, at.y};
    };
    EXPECT_EQ(corner("powders"), (Vec2{0, 0x164}));
    EXPECT_EQ(corner("preview_arrows"), (Vec2{0x158, 0x6E}));
    EXPECT_EQ(corner("preview"), (Vec2{0x16C, 0x78}));
    EXPECT_EQ(corner("build_up"), (Vec2{0x58, 0x9C}));
    EXPECT_EQ(corner("attributes"), (Vec2{0x18A, 0x64}));
    EXPECT_EQ(corner("actions"), (Vec2{0x70, 0x70}));
    EXPECT_EQ(corner("member_arrows"), (Vec2{0xE6, 0x12}));
    EXPECT_EQ(corner("board"), (Vec2{0x154, 0x78}));
    EXPECT_EQ(corner("trash"), (Vec2{0x232, 0x10C}));
    EXPECT_EQ(corner("list_arrows/left"), (Vec2{0x102, 0x48}));
    EXPECT_EQ(corner("list_arrows/right"), (Vec2{0x174, 0x48}));
    // The plates, two pixels in from retail's corner, three down, 26 apart.
    EXPECT_EQ(place("actions/weapon_actions/equip"), (Rect2{0x72, 0x73, 0x60, 23}));
    EXPECT_EQ(place("actions/weapon_actions/repair"), (Rect2{0x72, 0x73 + 3 * 0x1A, 0x60, 23}));
    EXPECT_EQ(place("actions/weapon_actions/discard"), (Rect2{0x70 + 0x64, 0x70 + 0x33, 0x60, 23}));
    EXPECT_EQ(corner("confirm_box"), (Vec2{0x46, 0x8C}));
    EXPECT_EQ(corner("confirm_answers"), (Vec2{0x88, 0xDD}));
    EXPECT_EQ(corner("break_box"), (Vec2{0x46, 0x88}));
    EXPECT_EQ(corner("break_answers"), (Vec2{0x88, 0xF3}));
    EXPECT_EQ(corner("discard_box"), (Vec2{0x154, 0x76}));
    EXPECT_EQ(corner("discard_answers"), (Vec2{0x190, 0xBE}));

    // What the cursor framed: retail's table of its places, and the frames it drew from them.
    EXPECT_EQ(place("card_cursor"), (Rect2{0xCD, 0x64, 0xCC, 0xC9}));
    EXPECT_EQ(place("empty_cursor"), (Rect2{0xD8, 0x76, 0xB8, 0x98}));
    EXPECT_EQ(corner("card_hand"), (Vec2{0xC0, 0xA5}));
    EXPECT_EQ(place("fitted_cursor"), (Rect2{0x58 + 0x12, 0xAA - 0x18, 0x6E, 0x6E}));
    EXPECT_EQ(place("board/item_board/attachment_cursor"), (Rect2{0x154 + 0xC, 0x7E - 8, 0x26, 0x26}));
    EXPECT_EQ(place("trash/trash_can/attachment_cursor"), (Rect2{0x220 + 0xC, 0x110 - 8, 0x26, 0x26}));
    EXPECT_EQ(place("actions/weapon_actions/discard_cursor"), (Rect2{0xB4 + 0x19, 0x70 + 0x2E - 4, 0x60, 0x18}));
    for (int i = 0; i < 7; i++) {
        const float row = static_cast<float>(i * 0x1A);
        EXPECT_EQ(place(std::format("actions/weapon_actions/cursors/{}/cursor", i)), (Rect2{0x50 + 0x19, 0x70 + row - 6, 0x60, 0x18})) << i;
        EXPECT_EQ(place(std::format("actions/weapon_actions/areas/{}/area", i)), (Rect2{114, 115 + row, 96, 26})) << i;
    }
    for (int i = 0; i < 5; i++) {
        const float row = static_cast<float>(i * 0x18);
        EXPECT_EQ(place(std::format("attributes/weapon_board/element/weapon_page_element/choice_cursors/{}/cursor", i)),
                  (Rect2{0x16E + 0x1A, row + 0x86 - 6, 0xC4, 0x18}))
            << i;
    }
    // From the card of the weapon being fitted, 80 from the left, where it settles.
    const auto fitted = [&](const std::string &path) {
        Rect2 at = place("cards/0/card/weapon_card/" + path);
        at.x += 80.0f - place("cards/0/card/weapon_card").x;
        return at;
    };
    const std::string pages = "board/weapon_board/";
    for (int i = 0; i < 10; i++) {
        const int column = i / 5;
        EXPECT_EQ(fitted(std::format("{}monster/weapon_page_monster/{}/{}/cursor", pages, column == 0 ? "left_cursors" : "right_cursors", i % 5)),
                  (Rect2{static_cast<float>(column * 0x68 + 0x28 + 0x1C), static_cast<float>((i % 5) * 0x18 + 0x112 - 6), 0x66, 0x18}))
            << i;
    }
    for (int i = 0; i < 6; i++) {
        const Rect2 expected = i < 2 ? Rect2{0x24 + 0x1C, static_cast<float>(i * 0x14 + 0x114 - 6), 0xCA, 0x18}
                                     : Rect2{0x2A + 0x1C, static_cast<float>((i - 2) * 0x10 + 0x148 - 6), 0xC4, 0x18};
        EXPECT_EQ(fitted(std::format("{}status/weapon_page_status/{}/{}/cursor", pages, i < 2 ? "gauge_cursors" : "value_cursors", i < 2 ? i : i - 2)), expected) << i;
    }
    for (int i = 0; i < 3; i++) {
        EXPECT_EQ(fitted(std::format("{}tab_areas/{}/area", pages, i)), (Rect2{static_cast<float>(80 + 56 * i), 240, 52, 32})) << i;
    }
    EXPECT_EQ(fitted(pages + "element/weapon_page_element/cursors/4/cursor"), (Rect2{0x2A + 0x1C, 4 * 0x18 + 0x112 - 6, 0xC4, 0x18}));

    std::vector<std::string> order;
    const auto              *menu = screen.Tree()->Find<Control>("weapon_menu");
    ASSERT_NE(menu, nullptr);
    for (std::size_t i = 0; i < menu->ChildCount() && menu->Child(i).Name() != "card_cursor"; i++) {
        order.push_back(menu->Child(i).Name());
    }
    EXPECT_EQ(order, (std::vector<std::string>{"faces_row", "faces_fade", "list_arrows", "cards", "names", "cards_fade", "abilities", "powders", "prompt", "dim",
                                               "preview_arrows", "preview", "build_up", "attributes", "actions", "member_arrows", "board", "trash", "held",
                                               "warning", "warning_message", "discard", "cursor"}));
}

// The Allies page's parts as shipped, every member's small gauges and panel, with weapons, water and HP of every kind, at the ring's rows odd and
// even, against the functions they were drawn with before, word for word.
TEST(MenuTree, TheShippedAlliesPartsDrawWhatRetailDrew) {
    for (const char *name : {"game.now_and_max.json", "game.status_badge.json", "game.ally_gauges.json", "game.ally_status.json", "game.ally_panel.json"}) {
        ReadShipped(name);
    }
    const auto                    save = std::make_unique<game::CSaveData>();
    game::CTexture                badge_sheet{};
    game::CTexture                stay{};
    std::array<game::CTexture, 4> letters{};
    struct Globals {
        decltype(game::BtlMenuStatusPt)        status = game::BtlMenuStatusPt;
        game::CSaveData                       *save = game::BtlMenuSaveDataPt;
        game::CTexture                        *badge = game::BtStatus;
        game::CTexture                        *stay = game::StayTex;
        std::array<game::CTexture *, 4>        fonts = {game::BtlAlpha, game::BtlKata, game::BtlHira, game::BtlEuro};
        s32                                    block = game::BtlMenuReadBlock;
        game::CTexture                        *weapons = game::WepIcon;
        game::CTexture                         icons = game::TexManager.textures[3];
        game::CTexture                         panel = game::TexManager.textures[4];
        decltype(game::TexManager.texture_max) texture_max = game::TexManager.texture_max;
        ~Globals() {
            game::BtlMenuStatusPt = status;
            game::BtlMenuSaveDataPt = save;
            game::BtStatus = badge;
            game::StayTex = stay;
            game::BtlAlpha = fonts[0];
            game::BtlKata = fonts[1];
            game::BtlHira = fonts[2];
            game::BtlEuro = fonts[3];
            game::BtlMenuReadBlock = block;
            game::WepIcon = weapons;
            game::TexManager.textures[3] = icons;
            game::TexManager.textures[4] = panel;
            game::TexManager.texture_max = texture_max;
        }
    } globals;
    game::BtlMenuStatusPt = save->GetDngStatus();
    game::BtlMenuSaveDataPt = save.get();
    game::BtStatus = &badge_sheet;
    game::StayTex = &stay;
    game::BtlAlpha = &letters[0];
    game::BtlKata = &letters[1];
    game::BtlHira = &letters[2];
    game::BtlEuro = &letters[3];
    game::BtlMenuReadBlock = -1; // No texture blocks here to reload.
    for (const auto &[index, name] : {std::pair{3, "wepicon"}, std::pair{4, "charastb"}}) {
        game::TexManager.textures[index] = {};
        game::TexManager.textures[index].block = -1;
        std::strcpy(game::TexManager.textures[index].name, name);
    }
    game::TexManager.texture_max = std::max<decltype(game::TexManager.texture_max)>(game::TexManager.texture_max, 5);
    game::WepIcon = &game::TexManager.textures[3];
    const std::uint64_t charastb = GamePicture(&game::TexManager.textures[4]).id;
    auto               &status = *game::BtlMenuStatusPt;

    GameScreen gauges("game:ally_gauges");
    GameScreen panel("game:ally_panel");

    std::set<std::array<float, 3>> fills;
    std::set<float>                drops;
    int                            badges = 0;
    int                            named = 0;
    int                            armed = 0;
    const auto                     same = [&](auto &&was, GameScreen &now) {
        RecordingCanvas before;
        RecordingCanvas after;
        {
            const game::ScopedTreeCanvas set(before);
            game::DrawMenuTree(was);
        }
        {
            const game::ScopedTreeCanvas set(after);
            game::DrawGameScreen(now);
        }
        // Retail drew what had faded away; the framework leaves it out.
        for (std::vector<RecordingCanvas::Op> *ops : {&before.ops, &after.ops}) {
            std::erase_if(*ops, [](const RecordingCanvas::Op &op) { return op.kind != "rect_shaded" ? op.color.a == 0.0f : op.corners.top_left.a == 0.0f; });
        }
        ASSERT_EQ(after.ops.size(), before.ops.size());
        for (std::size_t i = 0; i < before.ops.size(); i++) {
            SCOPED_TRACE(std::format("piece {}, {}", i, before.ops[i].kind));
            const RecordingCanvas::Op &a = after.ops[i];
            RecordingCanvas::Op        b = before.ops[i];
            if (b.picture == GamePicture(&badge_sheet).id) {
                EXPECT_NEAR(a.rect.y, b.rect.y, 4.0f) << "bobbing";
                b.rect.y = a.rect.y;
                badges++;
            }
            named += b.picture == GamePicture(&letters[0]).id || b.picture == GamePicture(&letters[3]).id ? 1 : 0;
            armed += b.picture == GamePicture(&game::TexManager.textures[3]).id ? 1 : 0;
            if (b.picture == charastb) {
                b.picture = MenuPicture("charastb").id;
                if (b.source.y == 136.0f && b.source.w == 16.0f) {
                    drops.insert(b.source.x);
                }
            }
            if (b.kind == "rect_shaded") {
                fills.insert({b.corners.top_left.r, b.corners.top_left.g, b.corners.top_left.b});
            }
            ASSERT_EQ(a.kind, b.kind);
            ASSERT_EQ(a.picture, b.picture);
            ASSERT_EQ(a.rect, b.rect);
            ASSERT_EQ(a.source, b.source);
            ASSERT_NEAR(a.color.r, b.color.r, 1e-5f);
            ASSERT_NEAR(a.color.g, b.color.g, 1e-5f);
            ASSERT_NEAR(a.color.b, b.color.b, 1e-5f);
            ASSERT_NEAR(a.color.a, b.color.a, 1e-5f);
            ASSERT_EQ(a.corners, b.corners);
        }
    };

    struct Ally {
        int   hp;
        int   max_hp;
        float left;
        int   durability;
        float water;
        float water_max;
        int   ailment;
    };
    const std::array<Ally, 10> allies = {{{50, 50, 30.0f, 30, 30.0f, 30.0f, 0},
                                          {200, 200, 98.5f, 99, 100.0f, 100.0f, 0},
                                          {14, 50, 0.4f, 33, 12.0f, 40.0f, 0},
                                          {15, 50, 9.9f, 33, 25.0f, 45.0f, int{game::AILMENT_POISON}},
                                          {7, 50, 5.0f, 12, 17.0f, 30.0f, 0},
                                          {8, 50, 12.0f, 12, 9.0f, 10.0f, 0},
                                          {0, 0, 1.0f, 1, 0.0f, 10.0f, 0},
                                          {77, 133, 60.2f, 71, 91.0f, 100.0f, 0},
                                          {1, 31, 0.0f, 45, 3.0f, 20.0f, 0},
                                          {0, 60, 45.0f, 45, 66.0f, 70.0f, 0}}};
    for (int chara = 0; chara < 6; chara++) {
        for (std::size_t g = 0; g < allies.size(); g++) {
            const Ally &ally = allies[g];
            status.party_size = 6;
            status.hp[chara] = static_cast<s16>(ally.hp);
            status.max_hp[chara] = static_cast<s16>(ally.max_hp);
            status.water_now[chara] = ally.water;
            status.water_max[chara] = ally.water_max;
            status.defense[chara] = static_cast<std::remove_reference_t<decltype(status.defense[chara])>>(g * 11);
            status.ailments[chara] = ally.ailment;
            status.ailment_frames[chara] = 100;
            status.equipped_weapon_slot[chara] = static_cast<s16>(g);
            game::WEAPON_HAVE &weapon = status.chara_weapons[chara][g];
            weapon = {};
            weapon.item_no = static_cast<s16>(game::ITEM_WEAPON_START + static_cast<int>(g));
            weapon.durability = static_cast<s16>(ally.durability);
            weapon.durability_f = ally.left;
            weapon.attack = static_cast<s16>(10 * g + 3);
            for (const int alpha : {0x80, 0x41, 0x05, 0}) {
                for (const int y : {0x5A, 0x5B, 0xD7, 0xDA, 0xDB, 0x122}) {
                    SCOPED_TRACE(std::format("member {} ally {} alpha {} y {}", chara, g, alpha, y));
                    game::SetAllyGauges(gauges.Values(), "", 211 + y % 7, y, chara, alpha);
                    same([&](Control &parent) { game::RetailAllies::AddOtherCharaStatus(parent, 211 + y % 7, y, chara, alpha); }, gauges);
                    if (HasFatalFailure()) {
                        return;
                    }
                }
                // At the front, and on its way there.
                for (const Vec2 at : {Vec2{247.0f, 117.0f}, Vec2{247.00002f, 116.99999f}, Vec2{249.6f, 98.3f}, Vec2{262.3f, 143.7f}, Vec2{300.7f, 18.04f}, Vec2{295.6f, 21.5f}, Vec2{280.2f, 12.4f}}) {
                    SCOPED_TRACE(std::format("member {} ally {} alpha {} at {} {}", chara, g, alpha, at.x, at.y));
                    game::SetAllyPanel(panel.Values(), "", at.x, at.y, chara, alpha);
                    same([&](Control &parent) { game::RetailAllies::AddSelCharaStatus(parent, at.x, at.y, chara, alpha); }, panel);
                    if (HasFatalFailure()) {
                        return;
                    }
                }
            }
        }
    }
    EXPECT_EQ(fills.size(), 4u) << "HP in its three colours, and the weapon's";
    EXPECT_EQ(drops.size(), 4u) << "a drop full and at each step less";
    EXPECT_GT(badges, 0);
    EXPECT_GT(named, 0) << "a name's letters";
    EXPECT_GT(armed, 0) << "a weapon's icon";

    // The badge, over a whole bob, four either side of the row retail had it at: at the ring's front, 68 from 116.99999 is 185.
    status.hp[0] = 0;
    float highest = 480.0f;
    for (int tick = 0; tick < 2 * 50 * 6; tick++) {
        game::SetAllyPanel(panel.Values(), "", 247.0f, 116.99999f, 0, 0x80);
        RecordingCanvas canvas;
        {
            const game::ScopedTreeCanvas set(canvas);
            game::DrawGameScreen(panel);
        }
        ASSERT_EQ(canvas.ops.back().picture, GamePicture(&badge_sheet).id);
        highest = std::min(highest, canvas.ops.back().rect.y);
    }
    EXPECT_EQ(highest, 181.0f);
}

// The Allies page as shipped: the ring, the message and the cursor in retail's order, and what the cursor frames and the mouse finds where the
// page's code had them.
TEST(MenuTree, TheShippedAlliesPagePlacesItsPartsWhereRetailDrewThem) {
    for (const char *name : {"game.now_and_max.json", "game.status_badge.json", "game.ally_gauges.json", "game.ally_status.json", "game.ally_panel.json",
                             "game.cursor_hand.json", "game.cursor_frame.json", "game.allies.json"}) {
        ReadShipped(name);
    }
    GameScreen screen("game:allies");
    // Retail's ring, a circle of 118 about its middle, and the frame round whoever's at its front.
    constexpr float kRadius = 118.0f;
    const Rect2     middle = screen.PlaceOf("allies/turntable");
    EXPECT_EQ(middle, (Rect2{394, 120, 0, 0}));
    EXPECT_EQ(screen.PlaceOf("allies/ring"), (Rect2{298, 50, 280, 280}));
    EXPECT_EQ(screen.PlaceOf("allies/member_cursor"), (Rect2{middle.x - kRadius - 184, middle.y - 26, 0x102, 0x82}));
    EXPECT_EQ(screen.PlaceOf("allies/empty_cursor"), (Rect2{middle.x - kRadius - 30, middle.y - 26, 0x6E, 0x82}));
    EXPECT_EQ(screen.PlaceOf("allies/member_hand").x, 60.0f);
    EXPECT_EQ(screen.PlaceOf("allies/empty_hand").x, 160.0f);

    std::vector<std::string> order;
    const auto              *page = screen.Tree()->Find<Control>("allies");
    ASSERT_NE(page, nullptr);
    for (std::size_t i = 0; i < page->ChildCount() && page->Child(i).Name() != "turntable"; i++) {
        order.push_back(page->Child(i).Name());
    }
    // The six members between the ring and the message, each their gauges, panel and face.
    EXPECT_EQ(order, (std::vector<std::string>{"ring_blended", "ring", "ring_done", "members", "message", "cursor"}));
    const auto &members = page->Child(3);
    ASSERT_EQ(members.ChildCount(), 6u);
    for (std::size_t i = 0; i < members.ChildCount(); i++) {
        ASSERT_EQ(members.Child(i).ChildCount(), 1u) << i;
        const auto &member = members.Child(i).Child(0);
        ASSERT_EQ(member.ChildCount(), 3u) << i;
        EXPECT_EQ(member.Child(0).Name(), "gauges");
        EXPECT_EQ(member.Child(1).Name(), "panel");
        EXPECT_EQ(member.Child(2).Name(), "face");
    }
}

// The Georama parts' page's pieces as shipped, every part of every village found and not, its chips placed, waiting and hidden, its residents spoken to
// and not, built in part and whole, against the functions they were drawn with before, word for word; the empty place, the count and an element's
// icon cut by the board's ends too.
TEST(MenuTree, TheShippedGeoramaPartsDrawWhatRetailDrew) {
    for (const char *name : {"game.build_count.json", "game.georama_chip.json", "game.georama_part.json", "game.georama_empty.json", "game.element_icon.json"}) {
        ReadShipped(name);
    }
    const auto save = std::make_unique<game::CSaveData>();
    const auto parts = std::make_unique<game::CEditPartsInfo>();
    constexpr std::array<const char *, 7> kNames = {"sozai", "holegray", "holegold", "obtip", "obperson", "complete", "stayframe"};
    const std::array<game::CTexture **, 7> kSheets = {&game::RetailGeorama::Sozai, &game::RetailGeorama::HoleGray, &game::RetailGeorama::HoleGold, &game::ObTip, &game::ObPerson,
                                                    &game::RetailGeorama::CompleteTex, &game::StayTex};
    struct Globals {
        game::CSaveData                       *save = game::SaveData;
        game::CEditPartsInfo                  *info = game::CommonMenuAtoraInfo;
        decltype(game::MenuAtoraSel.map_no)    map = game::MenuAtoraSel.map_no;
        std::array<game::CTexture *, 3>        sheets = {game::ObTip, game::ObPerson, game::StayTex};
        std::array<game::CTexture, 7>          textures{};
        decltype(game::TexManager.texture_max) texture_max = game::TexManager.texture_max;
        Globals() { std::copy_n(&game::TexManager.textures[3], textures.size(), textures.begin()); }
        ~Globals() {
            game::SaveData = save;
            game::CommonMenuAtoraInfo = info;
            game::MenuAtoraSel.map_no = map;
            game::ObTip = sheets[0];
            game::ObPerson = sheets[1];
            game::StayTex = sheets[2];
            std::copy(textures.begin(), textures.end(), &game::TexManager.textures[3]);
            game::TexManager.texture_max = texture_max;
        }
    } globals;
    game::SaveData = save.get();
    game::CommonMenuAtoraInfo = parts.get();
    for (std::size_t i = 0; i < kNames.size(); i++) {
        game::CTexture &texture = game::TexManager.textures[3 + i];
        texture = {};
        texture.block = -1;
        std::strcpy(texture.name, kNames[i]);
        *kSheets[i] = &texture;
    }
    game::TexManager.texture_max = std::max<decltype(game::TexManager.texture_max)>(game::TexManager.texture_max, 10);

    std::map<std::pair<std::string, std::pair<float, float>>, int> seen;
    const auto                                                     same = [&](auto &&was, const std::function<void()> &now) {
        RecordingCanvas before;
        RecordingCanvas after;
        {
            const game::ScopedTreeCanvas set(before);
            game::DrawMenuTree(was);
        }
        {
            const game::ScopedTreeCanvas set(after);
            now();
        }
        // Retail drew what had faded away; the framework leaves it out.
        for (std::vector<RecordingCanvas::Op> *ops : {&before.ops, &after.ops}) {
            std::erase_if(*ops, [](const RecordingCanvas::Op &op) { return op.color.a == 0.0f; });
        }
        ASSERT_EQ(after.ops.size(), before.ops.size());
        for (std::size_t i = 0; i < before.ops.size(); i++) {
            SCOPED_TRACE(std::format("piece {}, {}", i, before.ops[i].kind));
            const RecordingCanvas::Op &a = after.ops[i];
            const RecordingCanvas::Op &b = before.ops[i];
            // A picture the document names taken for the one the function was given.
            std::string name;
            for (std::size_t n = 0; n < kNames.size(); n++) {
                name = b.picture == GamePicture(*kSheets[n]).id ? kNames[n] : name;
            }
            ASSERT_NE(name, "");
            ASSERT_TRUE(a.picture == b.picture || a.picture == MenuPicture(name).id) << name;
            seen[{name, {b.source.x, b.source.y}}]++;
            ASSERT_EQ(a.kind, b.kind);
            ASSERT_EQ(a.rect, b.rect);
            ASSERT_EQ(a.source, b.source);
            ASSERT_NEAR(a.color.r, b.color.r, 1e-5f);
            ASSERT_NEAR(a.color.g, b.color.g, 1e-5f);
            ASSERT_NEAR(a.color.b, b.color.b, 1e-5f);
            ASSERT_NEAR(a.color.a, b.color.a, 1e-5f);
        }
    };

    // Two things the game's own parts never ask for, though it draws them: a slot hanging from the one above it, and a resident to speak to.
    struct Invented {
        game::EDIT_PARTS_ATRA kept = game::EditPartsData[0].parts[0];
        ~Invented() { game::EditPartsData[0].parts[0] = kept; }
    } invented;
    game::EditPartsData[0].parts[0].elements[3].required_element = 0;
    game::EditPartsData[0].parts[0].elements[4].npc_no = 0;
    game::EditPartsData[0].parts[0].elements[5].required_element = 2;

    GameScreen part("game:georama_part");
    int        drawn = 0;
    int        events = 0;
    for (int map = 0; map < 6; map++) {
        game::MenuAtoraSel.map_no = static_cast<s16>(map);
        for (int no = 0; no < 24; no++) {
            const game::EDIT_PARTS_ATRA *data = game::GetEditAtraPartsData(map, no);
            if (data == nullptr || data->max <= 0) {
                continue;
            }
            for (int state = 0; state < 12; state++) {
                game::EDITPARTS_INFO &info = parts->parts[no];
                info = {};
                info.parts_no = no;
                info.stock = state == 11 ? 0 : std::array<int, 3>{1, 7, 25}[static_cast<std::size_t>(state % 3)];
                info.placed = state % 4 == 3 ? info.stock : std::min(state, info.stock);
                info.obtained = state % 2;
                info.completion_flags = state == 7 ? 1 : 0;
                for (int i = 0; i < 6; i++) {
                    info.elements[i].id = data->elements[i].id;
                    info.elements[i].required_element = data->elements[i].required_element;
                    info.elements[i].npc_no = data->elements[i].npc_no;
                    info.elements[i].enabled = state % 4 == 3 || ((state * 5 + i * 3) % 7) < state % 4 * 2 ? 1 : 0;
                }
                for (int npc = 0; npc < 24; npc++) {
                    if (game::SV_GRD_NPC *record = save->GetGrdNPCData(map, npc)) {
                        record->flags = (npc + state) % 3 == 0 ? 0 : 2;
                        record->talk_message = state == 3 || state == 7 || (npc + state) % 2 == 0 ? 1 : 0;
                    }
                }
                // Enough ticks of each for the links to have bobbed both ways by the end.
                for (int tick = 0; tick < 8; tick++) {
                    for (const int y : {146, -40, 380, -101, 461}) {
                        SCOPED_TRACE(std::format("map {} part {} state {} tick {} y {}", map, no, state, tick, y));
                        const int  alpha = tick % 3 == 0 ? 0x33 : 0x80;
                        const bool set = game::SetGeoramaPart(part.Values(), "", 56, y, no, alpha);
                        ASSERT_EQ(set, y >= -100 && y <= 460);
                        if (set) {
                            part.Values().Set("position", Vec2{56.0f, static_cast<float>(y)});
                            same([&](Control &parent) { game::RetailGeorama::AddAtora(parent, 56, y, no, alpha); }, [&] { game::DrawGameScreen(part); });
                            drawn++;
                        }
                        if (HasFatalFailure()) {
                            return;
                        }
                    }
                }
                events += game::RetailGeorama::AtoraCompOrEvent(&info);
            }
        }
    }
    EXPECT_GT(drawn, 1000);
    EXPECT_GT(events, 0) << "a part complete, its event waiting";
    const auto count = [&](const char *name, float x, float y) { return seen[{name, {x, y}}]; };
    EXPECT_GT(count("sozai", 184, 390), 0) << "a link beside";
    EXPECT_GT(count("sozai", 184, 404), 0) << "and lower";
    EXPECT_GT(count("sozai", 172, 390), 0) << "a link above";
    EXPECT_GT(count("sozai", 172, 404), 0) << "and lower";
    EXPECT_GT(count("sozai", 220, 346), 0) << "a slot covered";
    EXPECT_GT(count("sozai", 0, 240), 0) << "a part without elements";
    EXPECT_GT(count("complete", 226, 0), 0) << "a resident to speak to";
    EXPECT_GT(count("complete", 0, 40), 0) << "a part complete";
    EXPECT_TRUE(std::ranges::any_of(seen, [](const auto &one) { return one.first.first == "holegold"; }));
    EXPECT_TRUE(std::ranges::any_of(seen, [](const auto &one) { return one.first.first == "obperson"; }));

    GameScreen empty("game:georama_empty");
    empty.Values().Set("position", Vec2{56.0f, 146.0f});
    empty.Values().Set("alpha", static_cast<double>(game::MenuAlpha(0x33)));
    empty.Values().Set("words", Vec2{game::GetMenuLangFlag() == 4 ? 54.0f : 64.0f, 44.0f});
    same([](Control &parent) { game::RetailGeorama::AddAtoraNothing(parent, 56, 146, 0x33); }, [&] { game::DrawGameScreen(empty); });

    // As the town draws it beside its bar.
    for (const auto &[stock, placed] : {std::pair{1, 0}, std::pair{9, 9}, std::pair{10, 1}, std::pair{25, 12}, std::pair{30, 30}}) {
        game::EDITPARTS_INFO info{};
        info.stock = stock;
        info.placed = placed;
        same([&](Control &parent) { game::RetailGeorama::AddAtraBuildNum(parent, &info, 500, 385, 0x80); },
             [&] { game::DrawMenuTree([&](Control &parent) { game::AddAtraBuildNum(parent, &info, 500, 385, 0x80); }); });
    }

    GameScreen icon("game:element_icon");
    for (int map = 0; map < 6; map++) {
        game::MenuAtoraSel.map_no = static_cast<s16>(map);
        for (const int element : {-1, 0, 5, 17, 40, 47}) {
            for (int y = 90; y < 290; y += 7) {
                SCOPED_TRACE(std::format("map {} element {} y {}", map, element, y));
                const bool set = game::SetElementIcon(icon.Values(), "", element, y, 0x81, 0x11D, 0x80);
                ASSERT_EQ(set, element >= 0 && y >= 0x81 - 35 && y < 0x11D);
                if (set) {
                    icon.Values().Set("position", Vec2{362.0f, static_cast<float>(y)});
                    same([&](Control &parent) { game::RetailGeorama::AddAtoraParts(parent, 362, y, element, 0x81, 0x11D, 0x80); }, [&] { game::DrawGameScreen(icon); });
                }
                if (HasFatalFailure()) {
                    return;
                }
            }
        }
    }
}

// The board of elements as shipped, wherever its rows have scrolled: the elements retail's loop over every one of them drew. And the picture of the
// game over the list's ends, as retail shaded its strips.
TEST(MenuTree, TheShippedGeoramaBoardAndFadeDrawWhatRetailDrew) {
    for (const char *name : {"game.element_icon.json", "game.board_cells.json", "game.village_tabs.json", "game.board_frame.json", "game.board_scroll_bar.json",
                             "game.board_count.json", "game.georama_board.json", "game.georama_fade.json"}) {
        ReadShipped(name);
    }
    game::CTexture       things{};
    game::CTexture       people{};
    game::CTexture       sheet{};
    game::PERSONAL_BOARD panel{};
    std::array<s16, 120> elements{};
    struct Globals {
        game::CTexture       *things = game::ObTip;
        game::CTexture       *people = game::ObPerson;
        game::PERSONAL_BOARD *board = game::PerBoardPt;
        game::CTexture       *village = game::VillageBar;
        game::CTexture       *sheet = game::PerBoardTex;
        s16                   map = game::MenuAtoraSel.map_no;
        ~Globals() {
            game::ObTip = things;
            game::ObPerson = people;
            game::PerBoardPt = board;
            game::VillageBar = village;
            game::PerBoardTex = sheet;
            game::MenuAtoraSel.map_no = map;
        }
    } globals;
    game::ObTip = &things;
    game::ObPerson = &people;
    game::VillageBar = nullptr;
    game::PerBoardTex = &sheet;
    game::PerBoardPt = &panel;
    game::MenuAtoraSel.map_no = 0;
    panel.menu_kind = game::PERSONAL_BOARD_ATLA;
    panel.page = game::BOARD_PAGE_ATLA_VILLAGE;
    panel.atla_elements = elements.data();
    for (std::size_t i = 0; i < elements.size(); i++) {
        elements[i] = std::array<s16, 7>{0, 5, 17, -1, 40, 47, 3}[i % 7];
    }
    const auto drawn = [](auto &&draw) {
        RecordingCanvas canvas;
        {
            const game::ScopedTreeCanvas set(canvas);
            draw();
        }
        return std::move(canvas.ops);
    };
    GameScreen board("game:georama_board");
    for (int row_y = 127; row_y > 127 - 20 * 40; row_y -= 9) {
        SCOPED_TRACE(row_y);
        const std::vector<RecordingCanvas::Op> before = drawn([&] {
            game::DrawMenuTree([&](Control &parent) {
                for (int i = 0; i < 120; i++) {
                    game::RetailGeorama::AddAtoraParts(parent, 0x168 + 2 + i % 5 * 0x28, row_y + 1 + i / 5 * 0x28, elements[static_cast<std::size_t>(i)], 0x81, 0x121 - 4, 0x41);
                }
            });
        });
        board.Values().Set("position", Vec2{0x154, 0x78});
        game::SetGeoramaBoard(board.Values(), "", 0x154, 0x78, row_y, game::BOARD_PAGE_ATLA_VILLAGE, true, 0x41);
        std::vector<RecordingCanvas::Op> after = drawn([&] { game::DrawGameScreen(board); });
        std::erase_if(after, [&](const RecordingCanvas::Op &op) { return op.picture != GamePicture(&things).id && op.picture != GamePicture(&people).id; });
        ASSERT_EQ(after.size(), before.size());
        ASSERT_GT(before.size(), 10u);
        for (std::size_t i = 0; i < before.size(); i++) {
            SCOPED_TRACE(i);
            ASSERT_EQ(after[i].kind, before[i].kind);
            ASSERT_EQ(after[i].picture, before[i].picture);
            ASSERT_EQ(after[i].rect, before[i].rect);
            ASSERT_EQ(after[i].source, before[i].source);
            ASSERT_EQ(after[i].color, before[i].color);
        }
    }

    GameScreen     fade("game:georama_fade");
    game::CTexture frame{};
    fade.Values().Set("visible", true);
    fade.Values().Set("picture", GamePicture(&frame));
    const std::vector<RecordingCanvas::Op> before = drawn([&] { game::RetailGeorama::FadeEffect(&frame); });
    const std::vector<RecordingCanvas::Op> after = drawn([&] { game::DrawGameScreen(fade); });
    ASSERT_EQ(before.size(), 6u);
    ASSERT_EQ(after.size(), before.size());
    for (std::size_t i = 0; i < before.size(); i++) {
        SCOPED_TRACE(i);
        EXPECT_EQ(after[i].kind, before[i].kind);
        EXPECT_EQ(after[i].picture, before[i].picture);
        EXPECT_EQ(after[i].rect, before[i].rect);
        EXPECT_EQ(after[i].source, before[i].source);
        EXPECT_EQ(after[i].corners, before[i].corners);
    }
}

// The Georama parts' page as shipped: its parts in retail's order, and what its cursor frames and its mouse finds where the page's code had them.
TEST(MenuTree, TheShippedGeoramaPagePlacesItsPartsWhereRetailDrewThem) {
    for (const char *name : {"game.build_count.json", "game.georama_chip.json", "game.georama_part.json", "game.georama_empty.json", "game.element_icon.json",
                             "game.board_cells.json", "game.village_tabs.json", "game.board_frame.json", "game.board_scroll_bar.json", "game.board_count.json",
                             "game.georama_board.json", "game.georama_fade.json", "game.page_arrows.json", "game.cursor_hand.json", "game.cursor_frame.json",
                             "game.georama_parts.json"}) {
        ReadShipped(name);
    }
    GameScreen &screen = game::GeoramaPartsScreen();
    const auto  place = [&](const std::string &path) { return screen.PlaceOf("georama_parts/" + path); };
    EXPECT_EQ(place("board"), (Rect2{0x154, 0x78, 256, 192}));
    EXPECT_EQ(place("board/georama_board/cell_area"), (Rect2{355, 124, 200, 160}));
    EXPECT_EQ(place("flash"), (Rect2{0x34, 0x8B, 0x10C, 0x82}));
    EXPECT_EQ(place("board_dim"), (Rect2{320, 0, 320, 480}));
    EXPECT_EQ(place("arrows").x, 0x146);
    EXPECT_EQ(place("left_arrow_area"), (Rect2{0x146 - 4, 62, 34, 32}));
    EXPECT_EQ(place("right_arrow_area"), (Rect2{0x20C - 4, 62, 34, 32}));
    EXPECT_EQ(place("list"), (Rect2{0x38, 146, 0, 0}));
    const Rect2 name = place("list/name");
    EXPECT_EQ((Vec2{name.x, name.y}), (Vec2{186, 146 + 92}));
    const Rect2 empty = place("list/empty_hand");
    EXPECT_EQ((Vec2{empty.x, empty.y}), (Vec2{76, 176}));

    // Retail's own sums for the hand and, from it, the frame.
    for (int cursor = 0; cursor <= 6; cursor++) {
        SCOPED_TRACE(cursor);
        const float x = cursor == 0 ? 56.0f : static_cast<float>((cursor + 2) % 3 * 0x2C + 0x92);
        const float y = cursor == 0 ? 176.0f : cursor < 4 ? 167.0f : 210.0f;
        const Rect2 framed = cursor == 0 ? Rect2{x + 2 + 0x15, y - 15 - 0xE, 0x56, 0x56} : Rect2{x + 3 + 0x15, y - 5 - 0xE, 0x24, 0x24};
        Rect2       frame;
        EXPECT_EQ(game::GeoramaPartsCursor(game::ATORA_SIDE_BOARD, cursor, frame), (Vec2{x, y}));
        EXPECT_EQ(frame, framed);
    }
    const auto top_row = std::exchange(game::MenuAtoraSel.board.top_row, 2);
    for (int cursor = 0; cursor < 40; cursor++) {
        SCOPED_TRACE(cursor);
        const float x = static_cast<float>(cursor % 5 * 0x28 + 0x14E);
        const float y = static_cast<float>(std::clamp(cursor / 5 - 2, 0, 3) * 0x28 + 0x8A);
        Rect2       frame;
        EXPECT_EQ(game::GeoramaPartsCursor(game::ATORA_SIDE_CHIP_LIST, cursor, frame), (Vec2{x, y}));
        EXPECT_EQ(frame, (Rect2{x + 0x15, y - 0xE, 0x24, 0x24}));
    }
    game::MenuAtoraSel.board.top_row = top_row;

    const auto names = [&](const std::string &path) {
        std::vector<std::string> order;
        const auto              *control = screen.Tree()->Find<Control>(path);
        for (std::size_t i = 0; control != nullptr && i < control->ChildCount(); i++) {
            order.push_back(control->Child(i).Name());
        }
        return order;
    };
    EXPECT_EQ(names("georama_parts"),
              (std::vector<std::string>{"list", "sign", "flash_blended", "flash", "flash_done", "fade", "board", "names", "names_fade", "arrows", "cursor", "opaque",
                                        "board_dim", "opaque_done", "dark", "warning", "left_arrow_area", "right_arrow_area"}));
    EXPECT_EQ(names("georama_parts/cursor"), (std::vector<std::string>{"held", "frame", "hand"}));
    EXPECT_EQ(names("georama_parts/board/georama_board"),
              (std::vector<std::string>{"cells", "elements", "tabs", "frame", "scroll_bar", "count", "cell_cursor", "cell_hand", "cell_area"}));
}

// The shops' tickets, price tags and balance as shipped, and the storage's board with its icons, wherever its rows have scrolled, against the
// functions they were drawn with before, word for word.
TEST(MenuTree, TheShippedShopPiecesDrawWhatRetailDrew) {
    for (const char *name : {"game.item_mark.json", "game.item_icon.json", "game.mark_equipped.json", "game.mark_reserved.json", "game.board_icons.json",
                             "game.board_cells.json", "game.board_tabs.json", "game.board_frame.json", "game.board_scroll_bar.json", "game.price_tag.json",
                             "game.shop_tickets.json", "game.shop_balance.json", "game.storage_board.json", "game.shop_board.json"}) {
        ReadShipped(name);
    }
    game::PERSONAL_BOARD panel{};
    struct Globals {
        game::PERSONAL_BOARD                  *board = game::PerBoardPt;
        game::CTexture                        *weapons = game::WepIcon;
        game::CTexture                        *items = game::ItemIcon;
        game::CTexture                        *sheet = game::RetailShop::ShopBoard;
        std::array<game::CTexture, 3>          textures{};
        decltype(game::TexManager.texture_max) texture_max = game::TexManager.texture_max;
        Globals() { std::copy_n(&game::TexManager.textures[3], textures.size(), textures.begin()); }
        ~Globals() {
            game::PerBoardPt = board;
            game::WepIcon = weapons;
            game::ItemIcon = items;
            game::RetailShop::ShopBoard = sheet;
            std::copy(textures.begin(), textures.end(), &game::TexManager.textures[3]);
            game::TexManager.texture_max = texture_max;
        }
    } globals;
    constexpr std::array<const char *, 3> kNames = {"shopbrd", "wepicon", "itemicon"};
    for (std::size_t i = 0; i < kNames.size(); i++) {
        game::CTexture &texture = game::TexManager.textures[3 + i];
        texture = {};
        texture.block = -1;
        std::strcpy(texture.name, kNames[i]);
    }
    game::TexManager.texture_max = std::max<decltype(game::TexManager.texture_max)>(game::TexManager.texture_max, 6);
    game::CTexture *const sheet = &game::TexManager.textures[3];
    game::RetailShop::ShopBoard = sheet;
    game::WepIcon = &game::TexManager.textures[4];
    game::ItemIcon = &game::TexManager.textures[5];
    game::PerBoardPt = &panel;
    panel.menu_kind = game::PERSONAL_BOARD_ITEM;

    int        pieces = 0;
    const auto same = [&](const std::function<void(Control &)> &was, GameScreen &now) {
        RecordingCanvas before;
        RecordingCanvas after;
        {
            const game::ScopedTreeCanvas set(before);
            game::DrawMenuTree(was);
        }
        {
            const game::ScopedTreeCanvas set(after);
            game::DrawGameScreen(now);
        }
        ASSERT_EQ(after.ops.size(), before.ops.size());
        for (std::size_t i = 0; i < before.ops.size(); i++) {
            SCOPED_TRACE(std::format("piece {}, {}", i, before.ops[i].kind));
            const RecordingCanvas::Op &a = after.ops[i];
            const RecordingCanvas::Op &b = before.ops[i];
            ASSERT_EQ(a.kind, b.kind);
            ASSERT_TRUE(a.picture == b.picture || (b.picture == GamePicture(sheet).id && a.picture == MenuPicture("shopbrd").id));
            ASSERT_EQ(a.rect, b.rect);
            ASSERT_EQ(a.source, b.source);
            ASSERT_EQ(a.color, b.color);
            ASSERT_EQ(a.corners, b.corners);
            pieces++;
        }
    };

    GameScreen tag("game:price_tag");
    for (const int money : {0, 1, 45, 999, 2500, 65535}) {
        for (const bool sold : {false, true}) {
            game::SetPriceTag(tag.Values(), "", sold, money, 74, 166);
            same([&](Control &parent) { game::RetailShop::AddBigSellTicket(parent, sold, money, 74, 166, 0x80); }, tag);
        }
    }

    GameScreen balance("game:shop_balance");
    for (const int sum : {0, 1, -1, 10, -99, 1234, -65535}) {
        game::RetailShop::bought = sum < 0 ? 500 - sum : 500;
        game::RetailShop::sold = sum < 0 ? 500 : 500 + sum;
        game::SetShopBalance(balance.Values(), "", sum);
        balance.Values().Set("position", Vec2{0x1C8, 0x120});
        // Nothing to pay or get: retail left its sign's place unset, and drew none.
        same([&](Control &parent) { game::RetailShop::AddMoneyCheckBoard2(parent, 0x1C8, 0x120, 0x80); }, balance);
    }

    GameScreen tickets("game:shop_tickets");
    const auto ticket = [](int cell) { return cell % 4 == 1 ? -1 : cell % 3 == 0 ? 1 : 0; };
    for (int y = 133; y > 133 - 18 * 40; y -= 7) {
        SCOPED_TRACE(y);
        game::SetShopTickets(tickets.Values(), "", 362, y, 0, 100, 0x81, 0x121, ticket);
        same(
            [&](Control &parent) {
                for (int cell = 0; cell < 100; cell++) {
                    if (ticket(cell) >= 0) {
                        game::RetailShop::AddSmallSellTicket(parent, ticket(cell), 362 + cell % 5 * 40, y + cell / 5 * 40, 0x81, 0x121, 0x80);
                    }
                }
            },
            tickets);
        if (HasFatalFailure()) {
            return;
        }
    }

    // The storage's: a page of weapons, attachments with their numbers and spheres with weapons.
    std::array<s16, 60> items{};
    std::array<u8, 60>  numbers{};
    for (std::size_t i = 0; i < items.size(); i++) {
        const int kind = static_cast<int>(i) % 5;
        items[i] = static_cast<s16>(i >= 30 || kind == 4 ? -1
                                    : kind == 0         ? game::ITEM_WEAPON_START + static_cast<int>(i)
                                    : kind == 1         ? game::ITEM_ATTACH_ATTACK
                                    : kind == 2         ? game::ITEM_ATTACH_SYNTHESIS_SPHERE
                                                        : game::ITEM_DUNGEON_START + static_cast<int>(i));
        numbers[i] = static_cast<u8>(kind == 1 ? 3 : 0);
    }
    GameScreen board("game:storage_board");
    for (int page = 0; page < 3; page++) {
        panel.page = page;
        for (int row_y = 138; row_y > 138 - 9 * 40; row_y -= 9) {
            SCOPED_TRACE(std::format("page {} row {}", page, row_y));
            float scroll = 150.0f;
            board.Values().Set("position", Vec2{0x32, 0x84});
            board.Values().Set("room", 60.0);
            board.Values().Set("held", 17.0);
            game::SetGoodsBoard(board.Values(), "", 0x32, 0x84, row_y, 0x32 + 0x18, 60, 60, scroll, 2, sheet,
                                [&](int cell) { return game::BoardItem{items[static_cast<std::size_t>(cell)], numbers[static_cast<std::size_t>(cell)]}; });
            game::SetItemTabs(board.Values(), "tabs.", page, sheet);
            float retail_scroll = 150.0f;
            same(
                [&](Control &parent) {
                    constexpr int x = 0x32;
                    constexpr int y = 0x84;
                    game::AddPersonalBoardCells(parent, 0, x + 0x14, row_y, y + 9, y + 0xA9, sheet, 0x80);
                    game::RetailShop::AddShopIcons(parent, items.data(), numbers.data(), 60, x + 0x18, row_y + 6, y + 9, y + 0xA9, 0x80);
                    game::AddPersonalBoardTag(parent, page, x, y, sheet, 1, 0x80);
                    game::AddPersonalBoardFrame(parent, x, y, sheet, 0x80);
                    game::AddPersonalBoardScrollBar(parent, 60, x, y, retail_scroll, 2, sheet, 0x80);
                    game::AddMenuSprite(parent, sheet, game::CRect_i_(x + 0xD2, y - 0x27, 0x30, 0x2F), game::CRect_i_(0x100, 0x90, 0x30, 0x30));
                    const game::RECT digits = {0x90, 0xDC, 12, 13};
                    game::AddMenuNumber(parent, 60, x + 0xF7, y - 0xE, sheet, digits, 1, 0x80);
                    game::AddMenuNumber(parent, 17, x + 0xF2, y - 0x22, sheet, digits, 1, 0x80);
                },
                board);
            EXPECT_EQ(scroll, retail_scroll);
            if (HasFatalFailure()) {
                return;
            }
        }
    }
    // The item shop's, its tickets, heading and button, up and pressed.
    GameScreen goods("game:shop_board");
    for (const bool pressed : {false, true}) {
        float           scroll = 150.0f;
        float           retail_scroll = 150.0f;
        constexpr int   x = 0x32;
        constexpr int   y = 0x78;
        constexpr int   row_y = 97;
        const auto      item = [&](int cell) { return game::BoardItem{items[static_cast<std::size_t>(cell)], numbers[static_cast<std::size_t>(cell)]}; };
        goods.Values().Set("position", Vec2{x, y});
        goods.Values().Set("pressed", pressed ? 1.0 : 0.0);
        game::SetGoodsBoard(goods.Values(), "", x, y, row_y, x + 0x16, 30, 30, scroll, 1, sheet, item);
        game::SetShopTickets(goods.Values(), "tickets.", 0x16, row_y + 6, y, 30, y + 9, y + 0xA9, ticket);
        same(
            [&](Control &parent) {
                game::AddPersonalBoardCells(parent, 0, x + 0x14, row_y, y + 9, y + 0xA9, sheet, 0x80);
                game::RetailShop::AddShopIcons(parent, items.data(), numbers.data(), 30, x + 0x16, row_y + 6, y + 9, y + 0xA9, 0x80);
                for (int cell = 0; cell < 30; cell++) {
                    if (ticket(cell) >= 0) {
                        game::RetailShop::AddSmallSellTicket(parent, ticket(cell), x + 0x16 + cell % 5 * 40, row_y + 6 + cell / 5 * 40, y + 9, y + 0xA9, 0x80);
                    }
                }
                game::AddMenuSprite(parent, sheet, game::CRect_i_(x, y - 0x13, 0x80, 0x14), game::CRect_i_(0x100, 0x7C, 0x80, 0x14));
                game::AddMenuSprite(parent, sheet, game::CRect_i_(x + 0x80, y - 0x13, 0x80, 0x14), game::CRect_i_(0x180, 0x1C, 0x80, 0x14));
                game::AddPersonalBoardFrame(parent, x, y, sheet, 0x80);
                game::AddPersonalBoardScrollBar(parent, 30, x, y, retail_scroll, 1, sheet, 0x80);
                game::AddMenuSprite(parent, sheet, game::CRect_i_(x + 0xA8, y + 0xAA, 0x60, 0x20), game::CRect_i_(pressed ? 0x190 : 0x130, 0x90, 0x60, 0x20));
            },
            goods);
    }
    EXPECT_GT(pieces, 5000);
}

// The item shop and the storage as shipped: their parts and their cursor's places where retail had them, in its order.
TEST(MenuTree, TheShippedShopsPlaceTheirPartsWhereRetailDrewThem) {
    const std::filesystem::path scenes = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() / "gameplay/ui/scenes";
    std::vector<std::string>    left;
    for (const auto &entry : std::filesystem::directory_iterator(scenes)) {
        left.push_back(entry.path().filename().string());
    }
    for (std::size_t tries = 0; !left.empty() && tries < 20; tries++) {
        std::erase_if(left, [](const std::string &name) {
            try {
                ReadShipped(name.c_str());
                return true;
            } catch (const std::exception &) {
                return false; // A part it names isn't read yet.
            }
        });
    }
    EXPECT_TRUE(left.empty()) << left.front();

    const auto names = [](GameScreen &screen, const std::string &path) {
        std::vector<std::string> order;
        const auto              *control = screen.Tree()->Find<Control>(path);
        for (std::size_t i = 0; control != nullptr && i < control->ChildCount() && !control->Child(i).Name().ends_with("_cursor"); i++) {
            order.push_back(control->Child(i).Name());
        }
        return order;
    };
    struct Page {
        const char *name;
        const char *boards;
        float       board_y;
        float       cursor_y; // ShopCurDraw's.
    };
    for (const Page &page : {Page{"item_shop", "shop", 0x78, 0x84}, Page{"storage", "storage", 0x84, 0x90}}) {
        SCOPED_TRACE(page.name);
        GameScreen screen(std::format("game:{}", page.name));
        const auto place = [&](const std::string &path) { return screen.PlaceOf(std::format("{}/{}", page.name, path)); };
        const auto part = [&](const std::string &path) {
            const Rect2 at = place(std::format("{}/{}", page.boards, path));
            return Vec2{at.x, at.y};
        };
        EXPECT_EQ(part("own"), (Vec2{0x154, page.board_y}));
        EXPECT_EQ(part("stock"), (Vec2{0x32, page.board_y}));
        EXPECT_EQ(part("trash"), (Vec2{0x232, page.board_y + 0x94}));
        EXPECT_EQ(part("money"), (Vec2{0x163, page.board_y + 0xA8}));
        EXPECT_EQ(part("heading"), (Vec2{0x4C, 0x2A}));
        EXPECT_EQ(part("stock_arrows"), (Vec2{0x38, 66}));
        EXPECT_EQ(part("own_arrows"), (Vec2{0x146, 66}));
        EXPECT_EQ(part("help"), (Vec2{318, 352}));
        // Retail's own sums: the hand at the board's cell, the frame 30 right and 10 up from it; the trash can from the player's board.
        for (const auto &[side, x] : {std::pair{"stock", 0x22}, std::pair{"own", 0x144}}) {
            const float hand_x = static_cast<float>(x);
            const Rect2 hand = place(std::string(side) + "_hand");
            EXPECT_EQ((Vec2{hand.x, hand.y}), (Vec2{hand_x, page.cursor_y}));
            EXPECT_EQ(place(std::string(side) + "_cursor"), (Rect2{hand_x + 0x1E, page.cursor_y - 0xA, 0x26, 0x26}));
        }
        EXPECT_EQ(place("trash_cursor"), (Rect2{0x144 + 0xE2 + 0x1E, page.cursor_y + 0x8C - 0xA, 0x26, 0x26}));
        const Rect2 landing = place("own_landing");
        EXPECT_EQ((Vec2{landing.x, landing.y}), (Vec2{0x16A, page.cursor_y + (page.board_y == 0x78 ? 2.0f : 0.0f)}));
        const Rect2 start = place("stock_start");
        EXPECT_EQ((Vec2{start.x, start.y}), (Vec2{0x34, 0x94}));
        const Rect2 trash = place("trash_hand");
        EXPECT_EQ((Vec2{trash.x, trash.y}), (Vec2{0x144 + 0xE2, page.cursor_y + 0x8C}));
        const Rect2 help = place(std::format("{}/help/message", page.boards));
        EXPECT_EQ((Vec2{help.x, help.y}), (Vec2{318 + 20, 352 + 12}));
    }
    const auto corner = [](GameScreen &screen, const std::string &path) {
        const Rect2 at = screen.PlaceOf(path);
        return Vec2{at.x, at.y};
    };
    GameScreen shop("game:item_shop");
    EXPECT_EQ(shop.PlaceOf("item_shop/button_cursor"), (Rect2{0x22 + 0x90 + 0x1E, 0x84 + 0x9E - 0xA, 0x64, 0x26}));
    EXPECT_EQ(corner(shop, "item_shop/button_hand"), (Vec2{0x22 + 0x90, 0x84 + 0x9E}));
    EXPECT_EQ(corner(shop, "item_shop/shop/balance"), (Vec2{0x1C8, 0x120}));
    EXPECT_EQ(corner(shop, "item_shop/caption"), (Vec2{0xB4, 480 - 0x58}));
    EXPECT_EQ(corner(shop, "item_shop/buy_prompt"), (Vec2{0x18 + 0x12C, 0xBE}));
    EXPECT_EQ(corner(shop, "item_shop/sell_prompt"), (Vec2{0x32 + 0x64, 0xBE}));
    EXPECT_EQ(shop.PlaceOf("item_shop/shop/stock/shop_board/button"), (Rect2{0x32 + 0xA8, 0x78 + 0xAA, 0x60, 0x20}));
    EXPECT_EQ(names(shop, "item_shop"), (std::vector<std::string>{"behind", "shop", "person", "help_text", "caption", "buy_prompt", "sell_prompt"}));
    EXPECT_EQ(names(shop, "item_shop/shop"), (std::vector<std::string>{"own", "trash", "money", "balance", "stock", "stock_arrows", "own_arrows", "moving", "cursor",
                                                                       "heading", "price", "own_tickets", "own_price", "help"}));
    EXPECT_EQ(names(shop, "item_shop/shop/cursor"), (std::vector<std::string>{"frame", "held", "hand"}));
    GameScreen storage("game:storage");
    EXPECT_EQ(corner(storage, "storage/stock_landing"), (Vec2{0x3E, 0x90}));
    EXPECT_EQ(corner(storage, "storage/own_start"), (Vec2{0x156, 0x94}));
    EXPECT_EQ(corner(storage, "storage/stock_caption"), (Vec2{0xB4, 480 - 0x5E}));
    EXPECT_EQ(corner(storage, "storage/own_caption"), (Vec2{0xB4, 480 - 0x5E}));
    EXPECT_EQ(corner(storage, "storage/storage/put_prompt"), (Vec2{0x96, 0xBE}));
    EXPECT_EQ(corner(storage, "storage/storage/take_prompt"), (Vec2{0x14A, 0xBE}));
    EXPECT_EQ(names(storage, "storage"), (std::vector<std::string>{"behind", "storage", "person", "help_text", "stock_caption", "own_caption"}));
    EXPECT_EQ(names(storage, "storage/storage"), (std::vector<std::string>{"own", "trash", "money", "stock", "stock_arrows", "own_arrows", "cursor", "heading",
                                                                           "moving", "put_prompt", "take_prompt", "help"}));
}

// The fishing exchange and records as shipped, their lists at a place of each, against the calls retail's boards were drawn with; and what the hand
// points at and the mouse finds where the code had them.
TEST(MenuTree, TheShippedFishingListsDrawWhatRetailDrew) {
    for (const char *name : {"game.item_mark.json", "game.item_icon.json", "game.help_window.json", "game.cursor_hand.json", "game.fish_exchange.json",
                             "game.fish_records.json"}) {
        ReadShipped(name);
    }
    struct Globals {
        std::array<game::CTexture, 2>          textures = {game::TexManager.textures[3], game::TexManager.textures[4]};
        decltype(game::TexManager.texture_max) texture_max = game::TexManager.texture_max;
        ~Globals() {
            std::copy(textures.begin(), textures.end(), &game::TexManager.textures[3]);
            game::TexManager.texture_max = texture_max;
        }
    } globals;
    for (const auto &[index, name] : {std::pair{3, "fishbrd"}, std::pair{4, "fprecbrd"}}) {
        game::TexManager.textures[index] = {};
        game::TexManager.textures[index].block = -1;
        std::strcpy(game::TexManager.textures[index].name, name);
    }
    game::TexManager.texture_max = std::max<decltype(game::TexManager.texture_max)>(game::TexManager.texture_max, 5);
    const auto same = [](auto &&was, GameScreen &now, game::CTexture *sheet, const char *name) {
        RecordingCanvas before;
        RecordingCanvas after;
        {
            const game::ScopedTreeCanvas set(before);
            was();
        }
        {
            const game::ScopedTreeCanvas set(after);
            game::DrawGameScreen(now);
        }
        ASSERT_EQ(after.ops.size(), before.ops.size());
        for (std::size_t i = 0; i < before.ops.size(); i++) {
            SCOPED_TRACE(std::format("piece {}", i));
            EXPECT_EQ(before.ops[i].picture, GamePicture(sheet).id);
            EXPECT_EQ(after.ops[i].picture, MenuPicture(name).id);
            EXPECT_EQ(after.ops[i].kind, before.ops[i].kind);
            EXPECT_EQ(after.ops[i].rect, before.ops[i].rect);
            EXPECT_EQ(after.ops[i].source, before.ops[i].source);
            EXPECT_EQ(after.ops[i].color, before.ops[i].color);
        }
    };
    constexpr int x = 0x9C;
    constexpr int y = 0x6A;
    constexpr int alpha = 0x41;
    // The bar of either, its thumb at `thumb` and as long as `length`, as the screens' code sets it.
    const auto set_bar = [](ScreenValues &values, int thumb, float length) {
        values.Set("is_ready", true);
        values.Set("alpha", static_cast<double>(game::MenuAlpha(alpha)));
        values.Set("rows", 5.0);
        values.Set("bar.position", Vec2{324.0f, static_cast<float>(thumb)});
        values.Set("bar.middle", Rect2{0.0f, 4.0f, 8.0f, static_cast<float>(static_cast<int>(length))});
        values.Set("bar.bottom", Vec2{0.0f, static_cast<float>(static_cast<int>(4.0f + length))});
    };

    game::CTexture *const       prizes = &game::TexManager.textures[3];
    GameScreen                  exchange("game:fish_exchange");
    constexpr std::array<int, 5> kPrices = {5, 15, 100, 1400, 2};
    for (int top = 0; top < 24; top++) {
        SCOPED_TRACE(top);
        const float rows = 28.0f;
        set_bar(exchange.Values(), static_cast<int>(40.0f + static_cast<float>(top) * (126.0f / rows)), 630.0f / rows - 8.0f);
        for (int i = 0; i < 5; i++) {
            exchange.Values().Set(std::format("rows.{}.has_icon", i), false);
            exchange.Values().Set(std::format("rows.{}.price", i), static_cast<double>(kPrices[static_cast<std::size_t>(i)]));
        }
        exchange.Values().Set("is_asking", true);
        exchange.Values().Set("has_hand", false);
        // The help window, drawn on its own elsewhere, left out.
        exchange.Values().Set("help.alpha", 0.0);
        same(
            [&] {
                game::RetailPicture::Draw(prizes, ui::Rect(0x50, 0x32, 0xF0, 0x28), ui::Rect(0, 0xD0, 0xF0, 0x28), alpha);
                game::RetailPicture::Draw(prizes, ui::Rect(x, y, 0x160, 0xD0), ui::Rect(0, 0, 0x160, 0xD0), alpha);
                game::RetailPicture::DrawColumn(prizes, x + 0x144, static_cast<int>(static_cast<float>(y + 0x28) + static_cast<float>(top) * (126.0f / rows)), 630.0f / rows - 8.0f,
                                        ui::Rect(0xF0, 0xD0, 8, 4), alpha);
                for (int i = 0; i < 5; i++) {
                    const int pos_y = y + 0x14 + i * 0x22;
                    game::RetailPicture::Draw(prizes, ui::Rect(x + 0x16 + 0x104, pos_y + 8, 0x20, 0x14), ui::Rect(0x1E0, 0xEC, 0x20, 0x14), alpha);
                    game::RetailPictureNumber::Draw(kPrices[static_cast<std::size_t>(i)], x + 0x16 + 0x106, pos_y + 6, prizes, ui::Rect(0x140, 0xEA, 0x10, 0x16), 1, alpha);
                }
                game::RetailPicture::Draw(prizes, ui::Rect(0x110, 0x102, 0x60, 0x1F), ui::Rect(0x1A0, 0, 0x60, 0x20), 0x80);
                game::RetailPicture::Draw(prizes, ui::Rect(0x110, 0x122, 0x60, 0x1F), ui::Rect(0x1A0, 0x20, 0x60, 0x20), 0x80);
            },
            exchange, prizes, "fishbrd");
    }

    game::CTexture *const ranks = &game::TexManager.textures[4];
    GameScreen            records("game:fish_records");
    for (const int top : {0, 7, 15}) {
        for (int cursor = top; cursor < top + 5; cursor++) {
            SCOPED_TRACE(std::format("top {} cursor {}", top, cursor));
            set_bar(records.Values(), static_cast<int>(42.0f + 6.3f * static_cast<float>(top)), 23.5f);
            records.Values().Set("has_garayan", cursor % 2 == 1);
            for (int i = 0; i < 5; i++) {
                const std::string row = std::format("rows.{}.", i);
                const int         rank = top + i;
                records.Values().Set(row + "chosen", rank == cursor ? 1.0 : 0.0);
                records.Values().Set(row + "medal", rank == 0 ? 0.0 : rank == cursor ? 2.0 : 1.0);
                records.Values().Set(row + "rank", static_cast<double>(rank + 1));
                records.Values().Set(row + "rank_shift", Vec2{rank >= 9 ? 7.0f : 0.0f, 0.0f});
                records.Values().Set(row + "has_size", rank % 3 != 2);
                records.Values().Set(row + "size", static_cast<double>(133 - rank * 5));
            }
            records.Values().Set("hand.position", Vec2{-1000, -1000});
            records.Tree()->Find<Control>("fish_records/hand")->modulate.a = 0.0f; // The hand, drawn on its own elsewhere, left out.
            same(
                [&] {
                    game::RetailPicture::Draw(ranks, ui::Rect(0x50, 0x32, 0x10C, 0x28), ui::Rect(0, 0xD0, 0x10C, 0x28), alpha);
                    game::RetailPicture::Draw(ranks, ui::Rect(x, y, 0x160, 0xD0), ui::Rect(0, 0, 0x160, 0xD0), alpha);
                    int      pos_x = x + 0x10;
                    ui::Rect head(0x160, 0x1A, 0x44, 0x1C);
                    int      widths[3] = {0x54, 0x5A, 0};
                    for (int i = 0; i <= 2; i++, head.y += head.h) {
                        if (i == 2) {
                            head.w = 0x74;
                        }
                        game::RetailPicture::Draw(ranks, ui::Rect(pos_x, y - 0xE, head.w, head.h - 1), head, alpha);
                        pos_x += widths[i];
                    }
                    game::RetailPicture::DrawColumn(ranks, x + 0x144, static_cast<int>(static_cast<float>(y + 0x2A) + 6.3f * static_cast<float>(top)), 23.5f,
                                            ui::Rect(0x110, 0xD0, 8, 4), alpha);
                    pos_x = x + 0x12;
                    int pos_y = y + 6;
                    for (int i = 0; i < 5; i++, pos_y += 0x22) {
                        const int rank_no = top + i;
                        ui::Rect  digits(0x158, 0xDC, 0xE, 0x12);
                        if (rank_no == cursor) {
                            digits.y += digits.h;
                        }
                        ui::Rect  medal(0x160, 0, 0x20, 0x1B);
                        const int medal_x = pos_x + 0x10;
                        if (rank_no != 0) {
                            medal.x += 0x20;
                            if (rank_no == cursor) {
                                medal.x += 0x20;
                            }
                        }
                        game::RetailPicture::Draw(ranks, ui::Rect(medal_x, pos_y + 0x14, medal.w, medal.h - 1), medal, alpha);
                        int number_x = medal_x + 0x14;
                        if (rank_no + 1 >= 10) {
                            number_x += digits.w >> 1;
                        }
                        game::RetailPictureNumber::Draw(rank_no + 1, number_x, pos_y + 0x18, ranks, digits, 1, alpha);
                        if (rank_no % 3 != 2) {
                            game::RetailPictureNumber::Draw(133 - rank_no * 5, pos_x + 0xFE, pos_y + 0x18, ranks, digits, 1, alpha);
                            game::RetailPicture::Draw(ranks, ui::Rect(pos_x + 0xFE, pos_y + 0x16, digits.w * 2, digits.h),
                                              ui::Rect(digits.x + digits.w * 10, digits.y, digits.w * 2, digits.h), alpha);
                        }
                    }
                    if (cursor % 2 == 1) {
                        game::RetailPicture::Draw(ranks, ui::Rect(x + 0x134, y + 0xB6, 0x28, 0x28), ui::Rect(0x1D8, 0xB4, 0x28, 0x28), alpha);
                    }
                },
                records, ranks, "fprecbrd");
        }
    }

    for (GameScreen *screen : {&exchange, &records}) {
        const std::string root = screen == &exchange ? "fish_exchange/" : "fish_records/";
        const Rect2       hand = screen->PlaceOf(root + "row_hand");
        EXPECT_EQ((Vec2{hand.x, hand.y}), (Vec2{x + 0x16 - 0x1C, y + 0x14}));
        EXPECT_EQ(screen->PlaceOf(root + "row_area"), (Rect2{0x9C + 0x16 - 0x1C, 0x6A + 0x14, 0x12E, 0x22}));
    }
    for (int i = 0; i < 2; i++) {
        const Rect2 hand = exchange.PlaceOf(std::format("fish_exchange/answer_hands/{}/answer_hand", i));
        EXPECT_EQ((Vec2{hand.x, hand.y}), (Vec2{0xF2, static_cast<float>((i << 5) + 0x102)}));
        EXPECT_EQ(exchange.PlaceOf(std::format("fish_exchange/answer_areas/{}/answer_area", i)), (Rect2{0xF2, static_cast<float>(0x102 + i * 0x20), 0x170 - 0xF2, 0x20}));
    }
    const Rect2 question = exchange.PlaceOf("fish_exchange/question");
    EXPECT_EQ((Vec2{question.x, question.y}), (Vec2{0xDC, 0x8C}));
    const Rect2 points = exchange.PlaceOf("fish_exchange/points");
    EXPECT_EQ((Vec2{points.x, points.y}), (Vec2{0x46, 0x160}));
    const Rect2 prize_name = exchange.PlaceOf("fish_exchange/names_place");
    EXPECT_EQ((Vec2{prize_name.x, prize_name.y}), (Vec2{x + 0x16 + 0x24, y + 0x14 + 4}));
    const Rect2 fish_name = records.PlaceOf("fish_records/names_place");
    EXPECT_EQ((Vec2{fish_name.x, fish_name.y}), (Vec2{x + 0x12 + 0x3E, y + 6 + 0x14}));
}

// The save screen's boards as shipped, at every row they scroll through: saves of every kind (the autosave, numbers of one digit to three, names, towns,
// times, parties), and an empty slot's, against the functions they were drawn with before, word for word.
TEST(MenuTree, TheShippedSaveBoardsDrawWhatRetailDrew) {
    ReadShipped("game.save_board.json");
    ReadShipped("game.save_new.json");
    const auto same = [](const std::function<void(Control &)> &was, GameScreen &now) {
        RecordingCanvas before;
        RecordingCanvas after;
        {
            const game::ScopedTreeCanvas set(before);
            // Its text's font on the tree, as the screen put it.
            game::DrawMenuTree([&](Control &parent) {
                parent.theme = RetailTheme();
                was(parent);
            });
        }
        {
            const game::ScopedTreeCanvas set(after);
            game::DrawGameScreen(now);
        }
        ASSERT_EQ(after.ops.size(), before.ops.size());
        for (std::size_t i = 0; i < before.ops.size(); i++) {
            SCOPED_TRACE(std::format("piece {}, {}", i, before.ops[i].kind));
            const RecordingCanvas::Op &a = after.ops[i];
            const RecordingCanvas::Op &b = before.ops[i];
            ASSERT_EQ(a.kind, b.kind);
            ASSERT_EQ(a.picture, b.picture);
            ASSERT_EQ(a.rect, b.rect);
            ASSERT_EQ(a.source, b.source);
            for (const auto &[one, other] : {std::pair{a.corners.top_left, b.corners.top_left}, std::pair{a.corners.bottom_right, b.corners.bottom_right}}) {
                ASSERT_NEAR(one.r, other.r, 1e-6f);
                ASSERT_NEAR(one.a, other.a, 1e-6f);
            }
        }
    };
    GameScreen board("game:save_board");
    GameScreen empty("game:save_new");
    int        drawn = 0;
    for (int y = -150; y < 480; y++) {
        SCOPED_TRACE(y);
        for (const int alpha : {0x80, 0x24}) {
            for (int kind = 0; kind < 6; kind++) {
                game::SAVEDATA_INFO info{};
                info.file_no = std::array<int, 6>{-1, 1, 9, 23, 104, 10}[static_cast<std::size_t>(kind)];
                info.play_time = std::array<int, 6>{0, 1499226, 0x1499700, 59 * 60, 3600 * 60 * 12 + 777, 216000}[static_cast<std::size_t>(kind)];
                info.quest_total = std::array<int, 6>{0, 7, 25, 104, 999, 10}[static_cast<std::size_t>(kind)];
                info.map_no = std::array<int, 6>{0, 14, 23, 60, 70, -1}[static_cast<std::size_t>(kind)];
                info.party_size = std::array<int, 6>{0, 1, 3, 4, 6, 2}[static_cast<std::size_t>(kind)];
                board.Values().Set("position", Vec2{140.0f, static_cast<float>(y)});
                game::SetSaveBoard(board.Values(), "", info, y, alpha);
                same([&](Control &parent) { game::RetailSave::AddSaveBoard(parent, &info, 140, y, alpha); }, board);
                drawn++;
                if (HasFatalFailure()) {
                    FAIL() << "kind " << kind << " alpha " << alpha;
                }
            }
        }
        const int even = y % 2 != 0 ? y + 1 : y;
        empty.Values().Set("position", Vec2{140.0f, static_cast<float>(even)});
        game::SetNewFileBoard(empty.Values(), "", even);
        same([&](Control &parent) { game::RetailSave::AddNewFileBoard(parent, 140, y); }, empty);
        if (HasFatalFailure()) {
            return;
        }
    }
    EXPECT_GT(drawn, 7000);
}

// The save and load screen as shipped: its parts and places where its code had them, and the board the mouse finds where the board is drawn.
TEST(MenuTree, TheShippedSaveScreenPlacesItsPartsWhereRetailDrewThem) {
    ReadShipped("game.menu_icon.json");
    for (const char *name : {"game.save_board.json", "game.save_new.json", "game.save_menu.json"}) {
        ReadShipped(name);
    }
    GameScreen screen("game:save_menu");
    const auto corner = [&](const std::string &path) {
        const Rect2 at = screen.PlaceOf("save_menu/" + path);
        return Vec2{at.x, at.y};
    };
    EXPECT_EQ(corner("list"), (Vec2{140, 150}));
    EXPECT_EQ(corner("hand_place"), (Vec2{0x78, 0xBC}));
    EXPECT_EQ(screen.PlaceOf("save_menu/load/icon"), (Rect2{0x46, 0x32, 0x3A, 0x27}));
    EXPECT_EQ(screen.PlaceOf("save_menu/load/title"), (Rect2{0x86, 0x37, 0x50, 0x1E}));
    EXPECT_EQ(corner("save_title"), (Vec2{0x46, 0x32}));
    EXPECT_EQ(corner("choice_message"), (Vec2{240, 154}));
    EXPECT_EQ(corner("card_message"), (Vec2{184, 152}));
    EXPECT_EQ(corner("slot_message"), (Vec2{246, 156}));
    EXPECT_EQ(corner("note_message"), (Vec2{196, 140}));
    EXPECT_EQ(corner("delete_message"), (Vec2{216, 180}));

    // The third of a list, chosen and settled: it stands at the list's place, the one before it a board's step above.
    const float kept = std::exchange(game::SaveMenu.board_y, 150.0f - 2 * 150.0f);
    EXPECT_EQ(game::SaveBoardArea(2), (Rect2{140, 150, 360, 126}));
    EXPECT_EQ(game::SaveBoardArea(1), (Rect2{140, 0, 360, 126}));
    game::SaveMenu.board_y = kept;

    std::vector<std::string> order;
    const auto              *page = screen.Tree()->Find<Control>("save_menu");
    ASSERT_NE(page, nullptr);
    for (std::size_t i = 0; i < page->ChildCount() && page->Child(i).Name() != "hand_place"; i++) {
        order.push_back(page->Child(i).Name());
    }
    EXPECT_EQ(order, (std::vector<std::string>{"black", "list", "message", "hand", "load", "save_title"}));
}

// The keys of every keyboard of the Register Name screen, the Japanese ones the PAL game can't show too, where retail's loops drew them, with their cells
// and their shadows.
TEST(MenuTree, TheNameKeyboardsKeysStandWhereRetailDrewThem) {
    using Retail = game::RetailName;
    game::CTexture sheet{};
    struct Globals {
        std::array<game::CTexture, 1>          euro = {game::TexManager.textures[3]};
        decltype(game::TexManager.texture_max) texture_max = game::TexManager.texture_max;
        ~Globals() {
            game::TexManager.textures[3] = euro[0];
            game::TexManager.texture_max = texture_max;
        }
    } globals;
    game::TexManager.textures[3] = {};
    game::TexManager.textures[3].block = -1;
    std::strcpy(game::TexManager.textures[3].name, "euro");
    game::TexManager.texture_max = std::max<decltype(game::TexManager.texture_max)>(game::TexManager.texture_max, 4);
    Retail::NameTemp = Retail::HiraTex = Retail::KataTex = Retail::AlphaTex = &sheet;
    for (int language = 0; language < 7; language++) {
        for (int mode = language == 0 ? 0 : 2; mode < 4; mode++) {
            SCOPED_TRACE(std::format("language {} keyboard {}", language, mode));
            Retail::NameSelect = {};
            Retail::NameSelect.input_mode = mode;
            Retail::NameSelect.language = language;
            RecordingCanvas canvas;
            {
                const game::ScopedTreeCanvas set(canvas);
                game::DrawMenuTree([](Control &parent) { Retail::AddNameTemplete(parent, 0x42, 0x9E, 0x80, 0x80); });
            }
            const std::vector<game::NameKey> keys = game::NameKeys(mode, language);
            std::size_t                      at = 2; // After the plate and the tab.
            for (const game::NameKey &key : keys) {
                if (key.shadow) {
                    ASSERT_LT(at, canvas.ops.size());
                    EXPECT_EQ(canvas.ops[at].rect, (Rect2{static_cast<float>(0x42 + 0x38 + key.x + 1), static_cast<float>(0x9E + 0x54 + key.y + 1), 22, 22}));
                    EXPECT_EQ(canvas.ops[at++].color.r, 0.0f);
                }
                ASSERT_LT(at, canvas.ops.size());
                ASSERT_EQ(canvas.ops[at].rect, (Rect2{static_cast<float>(0x42 + 0x38 + key.x), static_cast<float>(0x9E + 0x54 + key.y), 22, 22}));
                ASSERT_EQ(canvas.ops[at++].source, (Rect2{static_cast<float>(key.u), static_cast<float>(key.v), 22, 23}));
            }
            EXPECT_EQ(at, canvas.ops.size());
            EXPECT_LE(keys.size(), 90u) << "as many as the document repeats";
            EXPECT_GE(keys.size(), 34u);
        }
    }
}

// The Register Name screen as shipped: the frame round a letter as retail's drew in; its parts, its windows and the name's places where the code had them.
TEST(MenuTree, TheShippedNameScreenPlacesItsPartsWhereRetailDrewThem) {
    ReadShipped("game.name_frame.json");
    ReadShipped("game.name_entry.json");
    using Retail = game::RetailName;
    game::CTexture sheet{};
    Retail::NameTemp = &sheet;
    GameScreen frame("game:name_frame");
    for (int count = 0; count < 29; count++) {
        SCOPED_TRACE(count);
        Retail::NameSelect.frame = count;
        RecordingCanvas before;
        RecordingCanvas after;
        {
            const game::ScopedTreeCanvas set(before);
            game::DrawMenuTree([](Control &parent) { Retail::AddNameRegiWaku(parent, 172, 102, 30, 0x80, 0x41); });
        }
        const float inset = 0.1f * static_cast<float>(count);
        const auto  edge = [](float at) { return static_cast<float>(static_cast<int>(at)); };
        frame.Values().Set("rect", Rect2{edge(172 + inset), edge(102 + inset), edge(202 - inset) - edge(172 + inset), edge(132 - inset) - edge(102 + inset)});
        frame.Values().Set("bright", game::MenuGrey(0x80, 0x41));
        {
            const game::ScopedTreeCanvas set(after);
            game::DrawGameScreen(frame);
        }
        ASSERT_EQ(after.ops.size(), before.ops.size());
        for (std::size_t i = 0; i < before.ops.size(); i++) {
            EXPECT_EQ(after.ops[i].kind, before.ops[i].kind);
            EXPECT_EQ(after.ops[i].rect, before.ops[i].rect);
            EXPECT_EQ(after.ops[i].source, before.ops[i].source);
            EXPECT_EQ(after.ops[i].color, before.ops[i].color);
        }
    }

    GameScreen screen("game:name_entry");
    const auto place = [&](const std::string &path) { return screen.PlaceOf("name_entry/" + path); };
    constexpr float x = 0x3E; // Where retail's top of the screen started.
    constexpr float y = 0x36;
    EXPECT_EQ(place("heading/icon"), (Rect2{0x30, 0x21, 0x3C, 0x27}));
    EXPECT_EQ(place("heading/title"), (Rect2{0x6E, 0x24, 0xAE, 0x1F}));
    EXPECT_EQ(place("name/face"), (Rect2{x - 2, y + 14, 88, 88}));
    EXPECT_EQ(place("name/window/top_left"), (Rect2{x - 2 + 102, y + 14 + 16, 24, 24}));
    EXPECT_EQ(place("name/bar/middle"), (Rect2{x - 2 + 123, y + 14 + 16, 210, 23}));
    EXPECT_EQ(place("name/arrows/right"), (Rect2{x - 2 + 331, y + 14 + 25, 24, 24}));
    for (int slot = 0; slot < 10; slot++) {
        const float left = x + 110 + static_cast<float>(slot * 22);
        EXPECT_EQ(place(std::format("name/written/letters/{}/letter", slot)), (Rect2{x + 120 + static_cast<float>(slot * 22), y + 58, 22, 22}));
        EXPECT_EQ(place(std::format("name/lines/{}/line", slot)), (Rect2{x + 122 + static_cast<float>(slot * 22), y + 82, 18, 2}));
        EXPECT_EQ(place(std::format("name/slot_frames/{}/slot_frame", slot)), (Rect2{left, y + 48, 30, 30}));
        EXPECT_EQ(place(std::format("name/slot_arrows/{}/slot_arrow", slot)), (Rect2{left + 20, y + 48 - 20, 24, 24}));
    }
    EXPECT_EQ(place("keyboard/plate"), (Rect2{0x42, 0x9E, 0x200, 0x100}));
    const Rect2 keys = place("keyboard/keys");
    EXPECT_EQ((Vec2{keys.x, keys.y}), (Vec2{0x42 + 0x38, 0x9E + 0x54}));
    EXPECT_EQ(place("help"), (Rect2{0x1A3, 0x46, 0xB8, 0x51}));
    EXPECT_EQ(place("help_window"), (Rect2{0xAE, 0xAA, 0x12C, 0x60}));
    EXPECT_EQ(place("confirm_window"), (Rect2{0xD8, 0xB8, 0xDA, 0x60}));
    EXPECT_EQ(place("empty_window"), (Rect2{0xBA, 0xB8, 0x116, 0x60}));
    EXPECT_EQ(place("help_message"), (Rect2{0x1B6, 0x58, 0, 0}));
}

// Stand-in Powder's plate as shipped, in the game's language, the count over the words, against retail's calls; and the places of the quick
// change's and the element picker's ring and cursor.
TEST(MenuTree, TheShippedStandInPowderDrawsWhatRetailDrew) {
    for (const char *name : {"game.help_window.json", "game.stand_in_powder.json", "game.cursor_frame.json", "game.cursor_hand.json", "game.quick_change.json",
                             "game.element_picker.json"}) {
        ReadShipped(name);
    }
    struct Globals {
        std::array<game::CTexture, 2>          textures = {game::TexManager.textures[3], game::TexManager.textures[4]};
        decltype(game::TexManager.texture_max) texture_max = game::TexManager.texture_max;
        game::CTexture                        *stay = game::StayTex;
        ~Globals() {
            std::copy(textures.begin(), textures.end(), &game::TexManager.textures[3]);
            game::TexManager.texture_max = texture_max;
            game::StayTex = stay;
        }
    } globals;
    for (const auto &[index, name] : {std::pair{3, "quickchara"}, std::pair{4, "stayframe"}}) {
        game::TexManager.textures[index] = {};
        game::TexManager.textures[index].block = -1;
        std::strcpy(game::TexManager.textures[index].name, name);
    }
    game::TexManager.texture_max = std::max<decltype(game::TexManager.texture_max)>(game::TexManager.texture_max, 5);
    game::CTexture *const sheet = &game::TexManager.textures[3];
    game::StayTex = &game::TexManager.textures[4];
    GameScreen plate("game:stand_in_powder");
    const int  lang = game::GetMenuLangFlag();
    for (int alpha = 0x80; alpha > 0; alpha -= 4) {
        for (const auto &[money, count] : {std::pair{0, 0}, std::pair{324, 3}, std::pair{65535, 12}}) {
            SCOPED_TRACE(std::format("alpha {} money {} count {}", alpha, money, count));
            RecordingCanvas before;
            RecordingCanvas after;
            {
                const game::ScopedTreeCanvas set(before);
                game::DrawMenuTree([&](Control &parent) {
                    using game::CRect_i_;
                    game::AddMenuSprite(parent, sheet, CRect_i_(0x5C, 0x138, 0x1A, 0x1B), CRect_i_(0xA6, 0, 0x1A, 0x1C)).modulate.a = game::MenuAlpha(alpha);
                    game::AddMenuSprite(parent, sheet, CRect_i_(0x76, 0x138, 0x30, 0x1B), CRect_i_(0xC0, 0, 0x20, 0x1C)).modulate.a = game::MenuAlpha(alpha);
                    game::AddMenuSprite(parent, sheet, CRect_i_(0xA6, 0x138, 0x1A, 0x1B), CRect_i_(0xE0, 0, 0x1A, 0x1C)).modulate.a = game::MenuAlpha(alpha);
                    const game::RECT value_digits = {0x70, 0x74, 0xC, 0xC};
                    game::AddMenuNumber(parent, money, 0xB7, 0x140, sheet, value_digits, 0, alpha);
                    const float help_width[7] = {10.6f, 10.6f, 10.6f, 14.0f, 12.0f, 11.8f, 10.7f};
                    game::AddMenuHelpWin(parent, 100, 0x154, help_width[lang], 0.9f, alpha);
                    const u8 count_shift[7] = {0, 0, 0, 56, 28, 16, 0};
                    int      count_x = count_shift[lang];
                    game::AddMenuSprite(parent, sheet, CRect_i_(0x76, 0x164, 0x20, 0x20), CRect_i_(0, 0x60, 0x20, 0x20)).modulate.a = game::MenuAlpha(alpha);
                    game::AddMenuSprite(parent, sheet, CRect_i_(count_x + 0x104, 0x16C, 0x10, 0x10), CRect_i_(0x20, 0x60, 0x10, 0x10)).modulate.a = game::MenuAlpha(alpha);
                    // The words, a mark here.
                    parent.Add<Control>().draw.Connect([](Canvas &canvas, const Color &) { canvas.DrawRectBox({93.0f, 314.0f, 3.0f, 4.0f}, {}); });
                    const game::RECT count_digits = {0, 0x9E, 0xC, 0x12};
                    count_x += 0x122;
                    count_x += (count_digits.width >> 1) * game::GetNumberKeta(count);
                    game::AddMenuNumber(parent, count, count_x, 0x16C, game::StayTex, count_digits, 0, alpha, 0, 480);
                });
            }
            plate.Values().Set("words", ScreenStep([](Canvas &canvas, const Color &) { canvas.DrawRectBox({1.0f, 2.0f, 3.0f, 4.0f}, {}); }));
            game::SetStandInPowder(plate.Values(), "", money, count, alpha);
            {
                const game::ScopedTreeCanvas set(after);
                game::DrawMenuTree([&](Control &parent) {
                    // At its place in the quick change.
                    parent.SetPlace({92.0f, 312.0f}, {});
                    game::AddGameScreen(parent, plate, [](ScreenValues &) {});
                });
            }
            ASSERT_EQ(after.ops.size(), before.ops.size());
            for (std::size_t i = 0; i < before.ops.size(); i++) {
                SCOPED_TRACE(std::format("piece {}", i));
                const RecordingCanvas::Op &a = after.ops[i];
                const RecordingCanvas::Op &b = before.ops[i];
                EXPECT_EQ(a.kind, b.kind);
                EXPECT_TRUE(a.picture == b.picture || a.picture == MenuPicture(b.picture == GamePicture(sheet).id ? "quickchara" : "stayframe").id);
                EXPECT_EQ((Rect2{a.rect.x + 92, a.rect.y + 312, a.rect.w, a.rect.h}), b.rect);
                EXPECT_EQ(a.source, b.source);
                EXPECT_EQ(std::lround(a.color.a * 128.0f), std::lround(b.color.a * 128.0f));
            }
            if (HasFailure()) {
                return;
            }
        }
    }

    for (const char *name : {"quick_change", "element_picker"}) {
        SCOPED_TRACE(name);
        GameScreen screen(std::format("game:{}", name));
        const auto place = [&](const char *path) { return screen.PlaceOf(std::format("{}/{}", name, path)); };
        const Rect2 ring = place("ring"); // Where StartQuickChange's caller had the ring's middle.
        EXPECT_EQ((Vec2{ring.x, ring.y}), (Vec2{0x128, 0xD8}));
        EXPECT_EQ(place("ring_cursor"), (Rect2{ring.x - 60 - 11, ring.y - 12, 0x34, 0x34}));
        const Rect2 hand = place("ring_hand");
        EXPECT_EQ((Vec2{hand.x, hand.y}), (Vec2{ring.x - 60 - 32, ring.y + 6}));
    }
    GameScreen  quick("game:quick_change");
    const Rect2 powder = quick.PlaceOf("quick_change/powder");
    EXPECT_EQ((Vec2{powder.x, powder.y}), (Vec2{0x5C, 0x138}));
    const Rect2 words = quick.PlaceOf("quick_change/powder/stand_in_powder/words");
    EXPECT_EQ((Vec2{words.x, words.y}), (Vec2{0xA0, 0x154}));
}

// The weapon menu's list of a weapon's abilities, every one by itself and all the mixes a byte of them makes, and the Escape Powder's plate, as shipped,
// against what they were drawn with before, word for word; and the world map's parts where its code had them.
TEST(MenuTree, TheShippedAbilitiesAndEscapePlateDrawWhatRetailDrew) {
    for (const char *name : {"game.help_window.json", "game.money_board.json", "game.escape_powder.json", "game.weapon_abilities.json", "game.world_map.json"}) {
        ReadShipped(name);
    }
    const auto save = std::make_unique<game::CSaveData>();
    struct Globals {
        std::array<game::CTexture, 5>          textures{};
        decltype(game::TexManager.texture_max) texture_max = game::TexManager.texture_max;
        std::array<game::CTexture *, 5>        sheets = {game::PerBoardTex, game::BtStatus, game::StayTex, game::WepIcon, game::ItemIcon};
        decltype(game::BtlMenuStatusPt)        status = game::BtlMenuStatusPt;
        s32                                    block = game::BtlMenuReadBlock;
        Globals() { std::copy_n(&game::TexManager.textures[3], textures.size(), textures.begin()); }
        ~Globals() {
            std::copy(textures.begin(), textures.end(), &game::TexManager.textures[3]);
            game::TexManager.texture_max = texture_max;
            game::PerBoardTex = sheets[0];
            game::BtStatus = sheets[1];
            game::StayTex = sheets[2];
            game::WepIcon = sheets[3];
            game::ItemIcon = sheets[4];
            game::BtlMenuStatusPt = status;
            game::BtlMenuReadBlock = block;
        }
    } globals;
    constexpr std::array<const char *, 5> kNames = {"perbrd", "btstatus2", "stayframe", "charaface", "itemicon"};
    for (std::size_t i = 0; i < kNames.size(); i++) {
        game::CTexture &texture = game::TexManager.textures[3 + i];
        texture = {};
        texture.block = -1;
        std::strcpy(texture.name, kNames[i]);
    }
    game::TexManager.texture_max = std::max<decltype(game::TexManager.texture_max)>(game::TexManager.texture_max, 8);
    game::PerBoardTex = &game::TexManager.textures[3];
    game::BtStatus = &game::TexManager.textures[4];
    game::StayTex = &game::TexManager.textures[5];
    game::ItemIcon = &game::TexManager.textures[7];
    game::BtlMenuStatusPt = save->GetDngStatus();
    game::BtlMenuReadBlock = -1; // No texture blocks here to reload.
    int        pieces = 0;
    const auto same = [&](auto &&was, GameScreen &now) {
        RecordingCanvas before;
        RecordingCanvas after;
        {
            const game::ScopedTreeCanvas set(before);
            was();
        }
        {
            const game::ScopedTreeCanvas set(after);
            game::DrawGameScreen(now);
        }
        ASSERT_EQ(after.ops.size(), before.ops.size());
        for (std::size_t i = 0; i < before.ops.size(); i++) {
            SCOPED_TRACE(std::format("piece {}", i));
            const RecordingCanvas::Op &a = after.ops[i];
            const RecordingCanvas::Op &b = before.ops[i];
            bool                       named = a.picture == b.picture;
            for (std::size_t n = 0; n < kNames.size(); n++) {
                named = named || (b.picture == GamePicture(&game::TexManager.textures[3 + n]).id && a.picture == MenuPicture(kNames[n]).id);
            }
            EXPECT_TRUE(named);
            ASSERT_EQ(a.kind, b.kind);
            ASSERT_EQ(a.rect, b.rect);
            ASSERT_EQ(a.source, b.source);
            ASSERT_EQ(std::lround(a.color.a * 128.0f), std::lround(b.color.a * 128.0f));
            pieces++;
        }
    };

    GameScreen list("game:weapon_abilities");
    for (int mix = 1; mix < 1 << 13; mix += mix < 260 ? 1 : 37) {
        SCOPED_TRACE(mix);
        const int flags = mix << 1;
        const int count = std::popcount(static_cast<unsigned>(flags));
        game::SetWeaponAbilities(list.Values(), "", flags, count, 240, 174, 0x41);
        same([&] { game::RetailPlates::Abilities(240, 174, flags, count, 0x41); }, list);
        if (HasFatalFailure()) {
            return;
        }
    }
    EXPECT_GT(pieces, 5000);

    GameScreen escape("game:escape_powder");
    const auto language = game::BtlMenuNowLang;
    for (int lang = 0; lang < 7; lang++) {
        for (const int alpha : {0x80, 0x66, 0x30}) {
            for (const int count : {0, 3, 12}) {
                SCOPED_TRACE(std::format("language {} alpha {} count {}", lang, alpha, count));
                game::BtlMenuNowLang = static_cast<decltype(game::BtlMenuNowLang)>(lang);
                game::RetailPlates::BtlMenuNowLang = lang;
                game::RetailPlates::held = count;
                static_cast<game::CUserStatus *>(game::BtlMenuStatusPt)->money = 324;
                game::SetEscapePowder(escape.Values(), 324, count, alpha);
                same([&] { game::RetailPlates::EscapeItem(0x32, 0x160, alpha); }, escape);
            }
        }
    }
    game::BtlMenuNowLang = language;
    const Rect2 words = escape.PlaceOf("escape_powder/words");
    EXPECT_EQ((Vec2{words.x, words.y}), (Vec2{0x32 + 0x38, 0x160}));

    GameScreen  map("game:world_map");
    const Rect2 asked = map.PlaceOf("world_map/question/words");
    EXPECT_EQ((Vec2{asked.x, asked.y}), (Vec2{318 + 20, 352 + 12}));
    EXPECT_EQ(map.PlaceOf("world_map/hand/shadow"), (Rect2{2, 2, 0x1E, 0x20}));
    const Rect2 title = map.PlaceOf("world_map/title");
    EXPECT_EQ((Vec2{title.x, title.y}), (Vec2{0x3C, 0x28}));

    // The words run while their plate has faded away, as the game's message did.
    int  ran = 0;
    const ScreenStep mark([&ran](Canvas &, const Color &) { ran++; });
    escape.Values().Set("words", mark);
    list.Values().Set("words", mark);
    game::SetEscapePowder(escape.Values(), 324, 1, 0);
    game::SetWeaponAbilities(list.Values(), "", 2, 1, 240, 174, 0);
    RecordingCanvas faded;
    {
        const game::ScopedTreeCanvas set(faded);
        game::DrawGameScreen(escape);
        game::DrawGameScreen(list);
    }
    EXPECT_EQ(ran, 2);
    EXPECT_TRUE(faded.ops.empty());
}

// The event item board as shipped: its frame's columns and its slots against retail's calls, as narrow and as tall as it's made for each language; and
// the places its cursor, its bar and its words go by.
TEST(MenuTree, TheShippedEventItemBoardDrawsWhatRetailDrew) {
    for (const char *name : {"game.item_mark.json", "game.item_icon.json", "game.cursor_frame.json", "game.cursor_hand.json", "game.event_items.json"}) {
        ReadShipped(name);
    }
    game::CTexture sheet{};
    GameScreen     screen("game:event_items");
    constexpr int  x = 211;
    constexpr int  y = 222;
    constexpr int  alpha = 0x41;
    ScreenValues  &values = screen.Values();
    values.Set("board", Vec2{x, y});
    values.Set("alpha", static_cast<double>(game::MenuAlpha(alpha)));
    values.Set("sheet", GamePicture(&sheet));
    for (const auto &[taller, wider] : {std::pair{0, 0}, std::pair{16, 10}, std::pair{16, 20}, std::pair{16, 14}}) {
        for (int rows_y = 56; rows_y > 56 - 40; rows_y -= 7) {
            SCOPED_TRACE(std::format("taller {} wider {} rows at {}", taller, wider, rows_y));
            const float height = 228.0f + static_cast<float>(taller);
            const float edge = 6.0f + static_cast<float>(wider);
            values.Set("middle", Rect2{28.0f, 0.0f, 210.0f, height});
            values.Set("left_edge", Rect2{28.0f - edge, 0.0f, edge, height});
            values.Set("left", Rect2{8.0f - edge, 0.0f, 20.0f, height});
            values.Set("right_edge", Rect2{238.0f, 0.0f, edge, height});
            values.Set("right", Rect2{238.0f + edge, 0.0f, 32.0f, height});
            values.Set("bar", Rect2{246.0f + edge, 71.0f, 8.0f, 19.0f});
            values.Set("slots", Vec2{28.0f, static_cast<float>(rows_y)});
            values.Set("rows", 3.0);
            values.Set("item_rows", 0.0);
            for (int row = 0; row < 3; row++) {
                values.Set(std::format("rows.{}.slots", row), 5.0);
                for (int i = 0; i < 5; i++) {
                    values.Set(std::format("rows.{}.slots.{}.sheet", row, i), GamePicture(&sheet));
                    values.Set(std::format("rows.{}.slots.{}.cut", row, i), Vec2{y + 56, y + 136});
                }
            }
            RecordingCanvas before;
            RecordingCanvas after;
            {
                const game::ScopedTreeCanvas set(before);
                // Retail's rows of slots, cut to the window.
                for (int row = 0; row < 3; row++) {
                    int row_y = y + rows_y + row * 40;
                    int v = 0;
                    int cut = 0x28;
                    if (row_y >= y + 136) {
                        continue;
                    }
                    game::MenuTextureClip(row_y, v, cut, y + 56, y + 136);
                    for (int column = 0; column < 5; column++) {
                        game::RetailPicture::Draw(&sheet, ui::Rect(x + 28 + column * 42, row_y, 0x28, cut), ui::Rect(0x116, v, 0x28, cut), alpha);
                    }
                }
                const auto column = [&](int at, int width, int u, int picture_width) {
                    int down = y;
                    game::RetailPicture::Draw(&sheet, ui::Rect(at, down, width, 0x94), ui::Rect(u, 0, picture_width, 0x94), alpha);
                    down += 0x94;
                    game::RetailPicture::Draw(&sheet, ui::Rect(at, down, width, taller + 0x32), ui::Rect(u, 0x94, picture_width, 0x14), alpha);
                    down += taller + 0x32;
                    game::RetailPicture::Draw(&sheet, ui::Rect(at, down, width, 0x1E), ui::Rect(u, 0xC6, picture_width, 0x1E), alpha);
                };
                const int side = wider + 6;
                column(x + 0x1C, 0xD2, 0x1C, 0xD2);
                column(x + 0x1C - side, side, 0x14, 6);
                column(x + 8 - side, 0x14, 0, 0x14);
                column(x + 0xEE, side, 0xEC, 6);
                column(x + 0xEE + side, 0x20, 0xF4, 0x20);
                game::RetailPicture::Draw(&sheet, ui::Rect(x + 0xF6 + side, y + 71, 8, 19), ui::Rect(0, 0xE4, 8, 0xC), alpha);
            }
            screen.Tree()->Find<Control>("event_items/frame")->modulate.a = 0.0f; // The cursor's, drawn on their own elsewhere, left out.
            screen.Tree()->Find<Control>("event_items/hand")->modulate.a = 0.0f;
            {
                const game::ScopedTreeCanvas set(after);
                game::DrawGameScreen(screen);
            }
            ASSERT_GE(after.ops.size(), before.ops.size());
            std::erase_if(after.ops, [&](const RecordingCanvas::Op &op) { return op.rect.y >= static_cast<float>(y + 136) && op.source.x == 278.0f; });
            ASSERT_EQ(after.ops.size(), before.ops.size());
            for (std::size_t i = 0; i < before.ops.size(); i++) {
                SCOPED_TRACE(std::format("piece {}", i));
                EXPECT_EQ(after.ops[i].picture, before.ops[i].picture);
                EXPECT_EQ(after.ops[i].rect, before.ops[i].rect);
                EXPECT_EQ(after.ops[i].source, before.ops[i].source);
                EXPECT_EQ(after.ops[i].color, before.ops[i].color);
            }
        }
    }
    const auto place = [&](const char *path) {
        Rect2 at = screen.PlaceOf(std::format("event_items/board/{}", path));
        at.x -= x;
        at.y -= y;
        return at;
    };
    EXPECT_EQ(place("window"), (Rect2{0x1C, 0x38, 0xD2, 0x50}));
    EXPECT_EQ(place("slot_frame"), (Rect2{0x1C - 6, 0x38 - 5, 0x24, 0x24}));
    EXPECT_EQ(place("slot_hand"), (Rect2{6, 0x3C, 32, 32}));
    EXPECT_EQ(place("words"), (Rect2{20, 146, 0, 0}));
    EXPECT_EQ(place("bar_place").y, 0x3C);
}

// What's drawn the old way and from the documents, the same pieces in the same order; which of the new way's pictures stands for each of the old way's is
// kept, as the two name them differently.
class SamePieces {
public:
    void Check(const std::function<void()> &was, const std::function<void()> &now) {
        RecordingCanvas before;
        RecordingCanvas after;
        {
            const game::ScopedTreeCanvas set(before);
            was();
        }
        {
            const game::ScopedTreeCanvas set(after);
            now();
        }
        // What's of no width or height or not opaque at all isn't drawn by either, nor what stands far past the right edge, where a tiled picture stops.
        const auto nothing = [](const RecordingCanvas::Op &op) { return op.rect.w == 0.0f || op.rect.h == 0.0f || op.rect.x >= 2240.0f || (op.kind == "plain" && op.color.a == 0.0f); };
        std::erase_if(before.ops, nothing);
        std::erase_if(after.ops, nothing);
        if (after.ops.size() != before.ops.size()) {
            std::size_t first = 0;
            while (first < std::min(after.ops.size(), before.ops.size()) && after.ops[first].rect == before.ops[first].rect) {
                first++;
            }
            const auto where = [first](const RecordingCanvas &canvas) {
                if (first >= canvas.ops.size()) {
                    return std::string("nothing");
                }
                const RecordingCanvas::Op &op = canvas.ops[first];
                return std::format("{} at {}, {}, {} by {}", op.kind, op.rect.x, op.rect.y, op.rect.w, op.rect.h);
            };
            FAIL() << after.ops.size() << " pieces for " << before.ops.size() << ", first apart at " << first << ": " << where(after) << ", not " << where(before);
        }
        for (std::size_t i = 0; i < before.ops.size(); i++) {
            SCOPED_TRACE(std::format("piece {}, {}", i, before.ops[i].kind));
            const RecordingCanvas::Op &a = after.ops[i];
            const RecordingCanvas::Op &b = before.ops[i];
            ASSERT_EQ(a.kind, b.kind);
            ASSERT_EQ(a.rect, b.rect);
            ASSERT_EQ(a.source, b.source);
            ASSERT_EQ(a.turn, b.turn);
            ASSERT_EQ(m_pictures.try_emplace(b.picture, a.picture).first->second, a.picture);
            const auto near = [](const Color &one, const Color &other) {
                return std::abs(one.r - other.r) < 1e-5f && std::abs(one.g - other.g) < 1e-5f && std::abs(one.b - other.b) < 1e-5f && std::abs(one.a - other.a) < 1e-5f;
            };
            ASSERT_TRUE(near(a.color, b.color));
            ASSERT_TRUE(near(a.corners.top_left, b.corners.top_left) && near(a.corners.top_right, b.corners.top_right));
            ASSERT_TRUE(near(a.corners.bottom_left, b.corners.bottom_left) && near(a.corners.bottom_right, b.corners.bottom_right));
            pieces++;
        }
    }

    /** How many pictures have been told apart, and whether none stands for two. */
    std::size_t Pictures() const {
        std::set<std::uint64_t> seen;
        for (const auto &[old_one, new_one] : m_pictures) {
            seen.insert(new_one);
        }
        return seen.size() == m_pictures.size() ? seen.size() : 0;
    }

    /** Whether the pictures stand for the textures of the same names (HeldTextures'), where they were drawn at all. */
    void ExpectNames(std::initializer_list<const char *> names) const {
        int index = 3;
        for (const char *name : names) {
            const auto found = m_pictures.find(GamePicture(&game::TexManager.textures[index++]).id);
            if (found != m_pictures.end()) {
                EXPECT_EQ(found->second, MenuPicture(name).id) << name;
            }
        }
    }

    int pieces = 0;

private:
    std::map<std::uint64_t, std::uint64_t> m_pictures;
};

// Textures of these names held by the game while in scope, the ones before them again after.
class HeldTextures {
public:
    explicit HeldTextures(std::initializer_list<const char *> names) : m_count(names.size()), m_max(game::TexManager.texture_max) {
        std::copy_n(&game::TexManager.textures[3], m_count, std::back_inserter(m_were));
        int index = 3;
        for (const char *name : names) {
            game::TexManager.textures[index] = {};
            game::TexManager.textures[index].block = -1;
            std::strcpy(game::TexManager.textures[index].name, name);
            index++;
        }
        game::TexManager.texture_max = std::max<decltype(m_max)>(m_max, index);
    }
    HeldTextures(const HeldTextures &) = delete;
    HeldTextures &operator=(const HeldTextures &) = delete;
    ~HeldTextures() {
        std::ranges::copy(m_were, &game::TexManager.textures[3]);
        game::TexManager.texture_max = m_max;
    }

private:
    std::size_t                            m_count;
    decltype(game::TexManager.texture_max) m_max;
    std::vector<game::CTexture>            m_were;
};

// The minimap: every strength it's drawn at, found and unfound cells with a map and the crystal and without, and everything that shows on it.
TEST(MenuTree, TheShippedMinimapDrawsWhatRetailDrew) {
    ReadShipped("game.minimap.json");
    const HeldTextures held{"minimap1", "itempack"};
    GameScreen         screen("game:minimap");
    SamePieces         same;
    auto              &map = game::MainDungeonMap;
    auto              &monsters = game::MainMonstorUnit;
    auto              &items = game::MainRandomItem;
    for (int i = 0; i < 400; i++) {
        map.cells[i].parts_no = i % 5 == 3 ? game::MAP_PARTS_NONE : i % 7;
        map.cells[i].direction = i % 4;
        map.mask[i] = i % 3 == 0 ? 1 : 0;
    }
    for (int i = 0; i < 7; i++) {
        map.parts[i].direction_offset = i * 4;
    }
    const auto place = [](float *pos, int i) {
        pos[0] = static_cast<float>((i * 613) % 3000) + 0.7f;
        pos[1] = 0.0f;
        pos[2] = static_cast<float>((i * 977) % 3000) + 3.3f;
    };
    for (int i = 0; i < 3; i++) {
        map.trap_circle[i].state = i % 2;
        place(map.trap_circle[i].pos, i + 1);
    }
    for (int i = 0; i < 24; i++) {
        map.boxes[i].used = i % 4 != 0;
        map.boxes[i].closed = i % 5 != 0;
        place(map.boxes[i].pos, i + 10);
    }
    for (int i = 0; i < 8; i++) {
        map.atra[i].used = i % 3 != 0;
        place(map.atra[i].pos, i + 40);
    }
    for (int i = 0; i < 16; i++) {
        monsters.monster[i].state = static_cast<decltype(monsters.monster[i].state)>(i % 4 - 1);
        monsters.monster[i].revealed = i % 5 != 0;
        float pos[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        place(pos, i + 60);
        monsters.chara[i][0].SetPosition(pos);
    }
    for (int i = 0; i < 32; i++) {
        items.id[i] = i % 3 - 1;
        items.amount[i] = i % 2 == 0 ? -1 : 20;
        place(items.position[i], i + 90);
    }
    const auto were = std::tuple{game::UserStatus, game::BtEquipMap, game::BtEquipMasuisyou};
    auto       status = std::make_unique<game::CUserStatus>();
    game::UserStatus = status.get();
    for (int option = 0; option < 4; option++) {
        for (const auto &[has_map, crystal] : {std::pair{0, 0}, std::pair{1, 0}, std::pair{0, 1}, std::pair{1, 1}}) {
            for (int step = 0; step < 6; step++) {
                SCOPED_TRACE(std::format("option {} map {} crystal {} step {}", option, has_map, crystal, step));
                status->minimap_status = option;
                game::BtEquipMap = has_map;
                game::BtEquipMasuisyou = crystal;
                float pos[4] = {0.0f, 0.0f, 0.0f, 1.0f};
                place(pos, step * 7);
                const float angle = static_cast<float>(step) * 1.1f - 3.0f;
                same.Check(
                    [&] {
                        float given[4] = {pos[0], pos[1], pos[2], pos[3]};
                        game::RetailDungeon::DrawMiniMap(&map, given, angle);
                        game::RetailDungeon::DrawMapSymbol(&monsters);
                        game::RetailDungeon::MapSymbolDraw(items);
                    },
                    [&] {
                        map.SetMiniMap(screen.Values(), pos, angle);
                        monsters.SetMapSymbols(screen.Values());
                        items.SetMapSymbols(screen.Values());
                        game::DrawGameScreen(screen);
                    });
                if (HasFatalFailure()) {
                    return;
                }
            }
        }
    }
    std::tie(game::UserStatus, game::BtEquipMap, game::BtEquipMasuisyou) = were;
    EXPECT_GT(same.pieces, 10000);
    EXPECT_EQ(same.Pictures(), 2u);
}

// The floor's card, in each language and dungeon and for floors of one to three digits; a hit's number as it hops; the weapon's gauge as it fills; and the
// target's life.
TEST(MenuTree, TheShippedDungeonPiecesDrawWhatRetailDrew) {
    for (const char *name : {"game.floor_card.json", "game.hit_value.json", "game.weapon_gauge.json", "game.enemy_gauge.json", "game.lock_on.json", "game.pause.json"}) {
        ReadShipped(name);
    }
    const HeldTextures  held{"floorname", "itempack", "stayframe", "wepready"};
    game::CTexture     *card = &game::TexManager.textures[3];
    game::RetailDungeon::TEX_WepGage = &game::TexManager.textures[6];
    const auto were = std::tuple{game::UserStatus, game::LanguageCode, game::BtActStatus.action_gauge, game::BtActStatus.gauge_flash};
    auto       status = std::make_unique<game::CUserStatus>();
    game::UserStatus = status.get();
    SamePieces same;

    for (int language = 0; language < 7; language++) {
        game::LanguageCode = language;
        for (int dungeon = 0; dungeon < 7; dungeon++) {
            for (const int floor : {0, 8, 9, 14, 22, 98, 99, 104, 119}) {
                if (dungeon == game::DUNGEON_GALLERY_OF_TIME && floor > 23) {
                    continue;
                }
                for (const auto &[other_side, limit] : {std::pair{0, -1}, std::pair{1, 2}, std::pair{0, 2}}) {
                    SCOPED_TRACE(std::format("language {} dungeon {} floor {} side {} limit {}", language, dungeon, floor, other_side, limit));
                    status->res_limit_zone_current = limit;
                    const int alpha = 4 + floor;
                    same.Check([&] { game::RetailDungeon::StartMessageDraw(card, dungeon, floor, other_side, alpha); }, [&] { game::StartMessageDraw(card, dungeon, floor, other_side, alpha); });
                    if (HasFatalFailure()) {
                        return;
                    }
                }
            }
        }
    }

    GameScreen numbers("game:hit_value");
    for (const int kind : {game::HIT_VALUE_ZERO, game::HIT_VALUE_MONSTER, game::HIT_VALUE_GOLD, game::HIT_VALUE_PLAYER}) {
        for (const int amount : {0, 7, 43, 105, 2060, 31415}) {
            game::CHitValue value{};
            sceVu0FVECTOR   pos = {1.0f, 2.0f, 3.0f, 1.0f};
            value.EntryValue(pos, amount, kind, nullptr);
            for (int step = 0; step < 60 && value.active != 0; step++) {
                SCOPED_TRACE(std::format("kind {} amount {} step {}", kind, amount, step));
                const std::array<int, 4> at{300 + step, 211 - step, 0, 0};
                same.Check([&] { game::RetailDungeon::HitValue(value, at); },
                           [&] {
                               value.SetValues(numbers.Values(), at[0], at[1]);
                               game::DrawGameScreen(numbers);
                           });
                if (HasFatalFailure()) {
                    return;
                }
                value.Step();
            }
        }
    }

    GameScreen gauge("game:weapon_gauge");
    for (const int flash : {0, 1}) {
        for (const int alpha : {0x80, 0x43, 0x08}) {
            for (const float charge : {0.0f, 0.7f, 1.0f, 37.4f, 99.6f, 100.0f, 104.0f}) {
                SCOPED_TRACE(std::format("charge {} flash {} alpha {}", charge, flash, alpha));
                game::BtActStatus.action_gauge = charge;
                game::BtActStatus.gauge_flash = flash;
                same.Check([&] { game::RetailDungeon::WeaponGauge(alpha); },
                           [&] {
                               game::SetWeaponGauge(gauge.Values(), charge, flash != 0, alpha);
                               game::DrawGameScreen(gauge);
                           });
                if (HasFatalFailure()) {
                    return;
                }
            }
        }
    }
    // Below nothing, where the old call's rectangle ran back from its left edge, as did what it drew of the picture.
    game::SetWeaponGauge(gauge.Values(), -5.0f, false, 0x80);
    ASSERT_TRUE(gauge.Update());
    EXPECT_EQ(gauge.PlaceOf("weapon_gauge/charge"), (Rect2{0x42 - 5, 0x1AC, 5, 0x1C}));
    EXPECT_EQ(gauge.Tree()->Find<TextureRect>("weapon_gauge/charge")->region, (Rect2{0x1A - 5, 0x38, 5, 0x1C}));

    struct Save {
        game::CSaveData *was = game::SaveData;
        ~Save() { game::SaveData = was; }
    } restore_save;
    auto save = std::make_unique<game::CSaveData>();
    game::SaveData = save.get();
    for (const int x : {31, 32, 250, 608, 609}) {
        for (const int y : {-3, 0, 41, 480, 483}) {
            for (const int life : {0, 1, 30, 70}) {
                SCOPED_TRACE(std::format("target at {}, {} with {} of 70", x, y, life));
                const game::ENEMY_LIFE_GAGE target{.life_max = 70, .life = life, .x = x, .y = y, .on = 1, .draw = 1};
                game::ENEMY_LIFE_GAGE       left{};
                same.Check(
                    [&] {
                        game::EnemyLifeGage = target;
                        game::RetailDungeon::DrawTargetLife();
                        left = game::EnemyLifeGage;
                    },
                    [&] {
                        game::EnemyLifeGage = target;
                        game::DrawTargetLife();
                    });
                if (HasFatalFailure()) {
                    return;
                }
                EXPECT_EQ(game::EnemyLifeGage.y, left.y);
            }
        }
    }
    game::EnemyLifeGage = {};
    std::tie(game::UserStatus, game::LanguageCode, game::BtActStatus.action_gauge, game::BtActStatus.gauge_flash) = were;
    EXPECT_GT(same.pieces, 5000);
    EXPECT_EQ(same.Pictures(), 5u) << "four pictures, and a shade's, which has none";

    GameScreen corners("game:lock_on");
    GameScreen pause("game:pause");
    EXPECT_EQ(corners.Tree()->Find<TextureRect>("lock_on/top_left")->region, (Rect2{0, 0x20, 0x10, 0x10}));
    EXPECT_EQ(corners.Tree()->Find<TextureRect>("lock_on/top_right")->region, (Rect2{0, 0, 0x10, 0x10}));
    EXPECT_EQ(corners.Tree()->Find<TextureRect>("lock_on/bottom_left")->region, (Rect2{0, 0x30, 0x10, 0x10}));
    EXPECT_EQ(corners.Tree()->Find<TextureRect>("lock_on/bottom_right")->region, (Rect2{0, 0x10, 0x10, 0x10}));
    EXPECT_EQ(pause.PlaceOf("pause/caption"), (Rect2{0x100, 0xCC, 0x80, 0x28}));
    EXPECT_EQ(pause.Tree()->Find<TextureRect>("pause/caption")->region, (Rect2{0, 0, 0x80, 0x28}));
    corners.Values().Set("bottom_left", Vec2{30.0f, 90.0f});
    ASSERT_TRUE(corners.Update());
    EXPECT_EQ(corners.PlaceOf("lock_on/bottom_left"), (Rect2{30, 90, 0x10, 0x10}));
    EXPECT_EQ(corners.PlaceOf("lock_on/top_left"), (Rect2{0, 0, 0x10, 0x10}));
}

// The dungeon's HUD, whole: each member's HP, weapon and water as they run low and blink, sliding in and shaking, the active items, the floor's number, what
// the floor gives and the ailments.
TEST(MenuTree, TheShippedDungeonHudDrawsWhatRetailDrew) {
    for (const char *name : {"game.hud_number.json", "game.hud_gauge.json", "game.dungeon_hud.json", "game.hud_ailments.json"}) {
        ReadShipped(name);
    }
    const HeldTextures held{"itempack", "stayframe"};
    const auto         were = std::tuple{game::UserStatus, game::BtEquipMap, game::BtEquipMasuisyou, game::BtUraDongeon, game::BtBySpeedFlag, game::BtActStatus.hud_shake_y};
    auto               status = std::make_unique<game::CUserStatus>();
    game::UserStatus = status.get();
    game::BtStatusAlarmInit();
    SamePieces same;
    struct Member {
        float life;
        float life_max;
        float left;
        int   durability;
        int   experience;
        float water;
        float water_max;
    };
    constexpr std::array<Member, 8> members = {{{70, 70, 48.0f, 48, 60, 30.0f, 30.0f},
                                                {14, 70, 46.4f, 48, 100, 29.6f, 34.0f},
                                                {11, 70, 9.2f, 48, 20, 4.0f, 30.0f},
                                                {10, 70, 7.0f, 48, 0, 0.0f, 35.0f},
                                                {1, 50, 0.4f, 33, 50, 11.0f, 60.0f},
                                                {0, 50, 0.0f, 20, 33, 12.4f, 62.0f},
                                                {180, 180, 99.0f, 99, 99, 99.0f, 100.0f},
                                                {101, 120, 400.2f, 999, 40, 57.5f, 61.0f}}};
    int step = 0;
    for (const int y : {32, 31, -50, -49}) {
        for (const int shake : {0, 3, -4}) {
            for (std::size_t i = 0; i < members.size(); i++) {
                for (int tick = 0; tick < 4; tick++, step++) {
                    SCOPED_TRACE(std::format("y {} shake {} member {} step {}", y, shake, i, step));
                    const Member &member = members[i];
                    const int     chara = step % 6;
                    const int     slot = step % 10;
                    status->cur_chara = static_cast<decltype(status->cur_chara)>(chara);
                    status->equipped_weapon_slot[chara] = static_cast<std::remove_reference_t<decltype(status->equipped_weapon_slot[0])>>(slot);
                    status->cur_georama = static_cast<decltype(status->cur_georama)>(step % 7);
                    status->hp[chara] = static_cast<std::remove_reference_t<decltype(status->hp[0])>>(member.life);
                    status->max_hp[chara] = static_cast<std::remove_reference_t<decltype(status->max_hp[0])>>(member.life_max);
                    status->water_now[chara] = member.water;
                    status->water_max[chara] = member.water_max;
                    status->ailments[chara] = static_cast<std::remove_reference_t<decltype(status->ailments[0])>>(step % 32 == 0 ? ~0 : 1 << (step % 8));
                    game::WEAPON_HAVE &weapon = status->chara_weapons[chara][slot];
                    weapon.item_no = static_cast<decltype(weapon.item_no)>(game::defWeapon__2[chara] + step % 3);
                    weapon.durability = static_cast<decltype(weapon.durability)>(member.durability);
                    weapon.durability_f = member.left;
                    weapon.experience = static_cast<decltype(weapon.experience)>(member.experience);
                    for (int item = 0; item < 3; item++) {
                        const int which = (step + item) % 4;
                        status->item_pack.quick_item_slot[item] = static_cast<s16>(which == 0 ? -1 : which == 1 ? game::ITEM_UNUSED_156 : 150);
                        status->item_pack.quick_item_qty[item] = static_cast<std::remove_reference_t<decltype(status->item_pack.quick_item_qty[0])>>((step * 5 + item) % 24);
                    }
                    game::BtEquipMap = step % 2;
                    game::BtEquipMasuisyou = step / 2 % 2;
                    game::BtUraDongeon = step / 3 % 2;
                    game::BtBySpeedFlag = step % 5 != 0;
                    game::BtActStatus.hud_shake_y = shake;
                    game::BtStatusAlarmAnime();
                    game::RetailHud::statusRGBColor_15[3] = static_cast<u8>(game::statusAlarmRate);
                    const int floor = step % 3 == 0 ? game::maxFloorTbl__3[step % 7] - 1 : step % 24;
                    same.Check(
                        [&] {
                            game::RetailHud::topStatusInfo(y, step % 3, floor);
                            game::RetailHud::BtStatusErrDraw(y);
                        },
                        [&] {
                            game::topStatusInfo(y, step % 3, floor);
                            game::BtStatusErrDraw(y);
                        });
                    if (HasFatalFailure()) {
                        return;
                    }
                }
            }
        }
    }
    std::tie(game::UserStatus, game::BtEquipMap, game::BtEquipMasuisyou, game::BtUraDongeon, game::BtBySpeedFlag, game::BtActStatus.hud_shake_y) = were;
    EXPECT_GT(same.pieces, 10000);
    EXPECT_EQ(same.Pictures(), 4u) << "two sheets, and a box's and a shade's, which have none";

    // Experience of less than a pixel: the fill box's own way with less than nothing, back from its edge.
    GameScreen gauge("game:hud_gauge");
    game::SetHudGauge(gauge.Values(), "", {.now = 48.0f, .most = 48.0f, .shown = 48, .columns = 19, .track = 70, .gained = -1, .experience_y = 12, .has_gained = true});
    ASSERT_TRUE(gauge.Update());
    EXPECT_EQ(gauge.PlaceOf("hud_gauge/experience/track"), (Rect2{4, 12, 70, 2}));
    EXPECT_EQ(gauge.PlaceOf("hud_gauge/experience/gained"), (Rect2{3, 12, 1, 2}));
}

// The town's pieces: the day's banner in each language for numbers of one to four digits as it fades, a part's stock and how much of it is left, an event's
// pictures upright and turned, and the analysis page's bars as they rise.
TEST(MenuTree, TheShippedTownPiecesDrawWhatRetailDrew) {
    for (const char *name : {"game.day_banner.json", "game.build_count.json", "game.part_stock.json", "game.event_picture.json", "game.analysis_bars.json",
                             "game.town_clock.json", "game.town_pause.json", "game.map_cursor.json", "game.part_plate.json", "game.analysis_back.json", "game.analysis_line.json",
                             "game.analysis_headings.json"}) {
        ReadShipped(name);
    }
    const HeldTextures held{"whatsday", "stayframe", "anabar", "picture"};
    game::RetailTown::AnaBar = &game::TexManager.textures[5];
    const auto were = std::tuple{game::LanguageCode, game::NowTime, game::draw_day_cnt, game::draw_day_flag};
    struct Save {
        game::CSaveData *was = game::SaveData;
        ~Save() { game::SaveData = was; }
    } restore_save;
    auto save = std::make_unique<game::CSaveData>();
    game::SaveData = save.get();
    SamePieces same;

    for (int language = 0; language < 7; language++) {
        game::LanguageCode = language;
        for (const int day : {0, 8, 9, 41, 99, 360, 999, 2047}) {
            for (const float time : {1.0f, 7.0f, 13.0f, 20.0f}) {
                for (const float left : {4.9f, 3.0f, 0.5f, 0.01f}) {
                    SCOPED_TRACE(std::format("language {} day {} time {} left {}", language, day, time, left));
                    save->SetDay(day);
                    game::NowTime = time;
                    const auto drawn = [&](void (*draw)()) {
                        return [&, draw] {
                            game::draw_day_cnt = left;
                            game::draw_day_flag = 1;
                            draw();
                        };
                    };
                    same.Check(drawn(&game::RetailTown::DrawDay), drawn(&game::DrawDay));
                    if (HasFatalFailure()) {
                        return;
                    }
                }
            }
        }
    }
    std::tie(game::LanguageCode, game::NowTime, game::draw_day_cnt, game::draw_day_flag) = were;

    GameScreen stock("game:part_stock");
    for (const auto &[has, placed] : {std::pair{1, 0}, std::pair{3, 1}, std::pair{8, 8}, std::pair{12, 1}, std::pair{20, 17}}) {
        SCOPED_TRACE(std::format("{} placed of {}", placed, has));
        game::EDITPARTS_INFO info{};
        info.stock = static_cast<decltype(info.stock)>(has);
        info.placed = static_cast<decltype(info.placed)>(placed);
        same.Check([&] { game::RetailTown::PartStock(&info); },
                   [&] {
                       stock.Values().Set("left", static_cast<double>((has - placed) * 100 / has));
                       game::SetBuildCount(stock.Values(), "count.", info, 0x80);
                       game::DrawGameScreen(stock);
                   });
        ASSERT_FALSE(HasFatalFailure());
    }

    GameScreen picture("game:event_picture");
    auto       sprite = std::make_unique<game::ED_SPRITE>();
    sprite->texture = game::TexManager.textures[6];
    for (int i = 0; i < 24; i++) {
        SCOPED_TRACE(i);
        sprite->rotated = static_cast<s16>(i % 2);
        sprite->red = static_cast<s16>(i * 11);
        sprite->green = 128;
        sprite->blue = static_cast<s16>(255 - i);
        sprite->alpha = static_cast<s16>(128 - i * 5);
        sprite->rotation = static_cast<float>(i) * 0.3f - 2.0f;
        sprite->rotation_x = static_cast<s16>(i * 3);
        sprite->rotation_y = static_cast<s16>(40 - i);
        const game::CRect_i_ screen(i * 7 - 20, 30 - i, 60 + i, 90);
        const game::CRect_i_ texel(i, 2 * i, 64, 48);
        same.Check([&] { game::RetailTown::EventPicture(sprite.get(), screen, texel, false); },
                   [&] {
                       game::SetEventPicture(picture.Values(), *sprite, screen, texel, false);
                       game::DrawGameScreen(picture);
                   });
        ASSERT_FALSE(HasFatalFailure());
    }

    sprite->rotated = 0;
    for (const bool holds : {false, true}) {
        for (const int width : {639, 640, 700}) {
            game::SetEventPicture(picture.Values(), *sprite, game::CRect_i_(0, 0, width, 480), game::CRect_i_(0, 0, 320, 224), holds);
            EXPECT_EQ(std::get<bool>(*picture.Values().Get("has_sides")), holds && width >= 640);
        }
    }
    for (const auto &[screen, texel] : {std::pair{game::CRect_i_(9, 9, -20, 30), game::CRect_i_(0, 0, 8, 8)}, std::pair{game::CRect_i_(9, 9, 20, 30), game::CRect_i_(0, 0, 0, 8)}}) {
        game::SetEventPicture(picture.Values(), *sprite, screen, texel, true);
        EXPECT_TRUE(std::get<bool>(*picture.Values().Get("is_mirrored")));
        EXPECT_FALSE(std::get<bool>(*picture.Values().Get("is_upright")));
        EXPECT_FALSE(std::get<bool>(*picture.Values().Get("has_sides")));
    }

    GameScreen back("game:analysis_back");
    GameScreen line("game:analysis_line");
    const auto by_place = [](const std::function<void()> &draw) {
        // Its pieces don't overlap, and are drawn by rows now rather than by columns: in one order for both.
        return [&draw] {
            RecordingCanvas pieces;
            {
                const game::ScopedTreeCanvas set(pieces);
                draw();
            }
            std::ranges::sort(pieces.ops, {}, [](const RecordingCanvas::Op &op) { return std::pair{op.rect.y, op.rect.x}; });
            for (const RecordingCanvas::Op &op : pieces.ops) {
                game::TreeCanvas()->DrawTextureAs({.id = op.picture}, op.rect, op.source, op.color, op.kind == "plain" ? SpriteCall::Plain : op.kind == "coloured" ? SpriteCall::MenuColoured : SpriteCall::Menu);
            }
        };
    };
    for (int step = 0; step < 0x10E; step += 7) {
        SCOPED_TRACE(step);
        const std::function<void()> was = [&] { game::RetailTown::AnalyzeBackDraw(step, 0x80 - step / 3, 0x10 + step / 6); };
        const std::function<void()> now = [&] {
            back.Values().Set("scroll", Vec2{static_cast<float>(step / 5 - 0x36), 0.0f});
            back.Values().Set("colour", game::MenuGrey(0x10 + step / 6, 0x80 - step / 3));
            game::DrawGameScreen(back);
        };
        same.Check(by_place(was), by_place(now));
        ASSERT_FALSE(HasFatalFailure());
    }
    for (int bar = 0; bar <= 640; bar += 20) {
        SCOPED_TRACE(bar);
        same.Check([&] { game::RetailTown::AnalyzeLineGrowing(static_cast<float>(bar)); },
                   [&] {
                       line.Values().Set("line", static_cast<double>(bar));
                       for (int i = 0; i < 3; i++) {
                           const int width = std::clamp(bar - (0x75 + i * 0xB5), 0, 0x3C);
                           line.Values().Set(std::format("shadows.{}.is_shown", i), width > 0);
                           line.Values().Set(std::format("shadows.{}.width", i), static_cast<double>(width));
                       }
                       game::DrawGameScreen(line);
                   });
        ASSERT_FALSE(HasFatalFailure());
    }
    same.Check([] { game::RetailTown::AnalyzeLine({1.0f, 0.0f, 3.0f}); },
               [&] {
                   line.Values().Set("line", 640.0);
                   for (int i = 0; i < 3; i++) {
                       line.Values().Set(std::format("shadows.{}.is_shown", i), i != 1);
                       line.Values().Set(std::format("shadows.{}.width", i), 60.0);
                   }
                   game::DrawGameScreen(line);
               });
    ASSERT_FALSE(HasFatalFailure());

    GameScreen bars("game:analysis_bars");
    for (const auto &percent : {std::array{0.0f, 0.0f, 0.0f}, std::array{100.0f, 100.0f, 100.0f}, std::array{37.4f, 9.0f, 100.0f}, std::array{89.9f, 0.0f, 19.0f}}) {
        std::array<float, 3> target{};
        std::ranges::transform(percent, target.begin(), [](float of) { return 144.0f * of / 100.0f; });
        std::array<float, 3> before{};
        std::array<float, 3> after{};
        for (int step = 0; step < 120; step++) {
            SCOPED_TRACE(std::format("{} {} {} step {}", percent[0], percent[1], percent[2], step));
            same.Check([&] { game::RetailTown::AnalyzeBars(before, target, percent); },
                       [&] {
                           game::SetAnalyzeBars(bars.Values(), after, target, percent, 2.0f);
                           game::DrawGameScreen(bars);
                       });
            if (HasFatalFailure()) {
                return;
            }
            ASSERT_EQ(before, after);
        }
    }
    EXPECT_GT(same.pieces, 10000);
    EXPECT_EQ(same.Pictures(), 5u) << "four pictures, and a box's, which has none";

    // What stands still or is only moved, as each was drawn.
    const auto pieces_of = [](GameScreen &screen) {
        RecordingCanvas              canvas;
        const game::ScopedTreeCanvas set(canvas);
        game::DrawGameScreen(screen);
        return canvas.ops;
    };
    GameScreen clock("game:town_clock");
    clock.Values().Set("time", 0.75);
    const auto clock_pieces = pieces_of(clock);
    ASSERT_EQ(clock_pieces.size(), 2u);
    EXPECT_EQ(clock_pieces[0].kind, "plain");
    EXPECT_EQ(clock_pieces[0].color, (Color{}));
    EXPECT_EQ(clock_pieces[1].kind, "turned");
    EXPECT_EQ(clock_pieces[1].turn, (Turn{.pivot = {12.0f, 40.0f}, .angle = 0.75f, .call = TurnCall::Editor}));
    GameScreen pause("game:town_pause");
    const auto pause_pieces = pieces_of(pause);
    ASSERT_EQ(pause_pieces.size(), 2u);
    EXPECT_EQ(pause_pieces[0].kind, "rect_box");
    EXPECT_EQ(pause_pieces[0].rect, (Rect2{0, 0, 640, 480}));
    EXPECT_EQ(pause_pieces[0].color, (Color{0.0f, 0.0f, 0.0f, 0.5f}));
    EXPECT_EQ(pause_pieces[1].kind, "plain");
    GameScreen plate("game:part_plate");
    for (const bool few : {false, true}) {
        plate.Values().Set("few", few ? 1.0 : 0.0);
        const auto plate_pieces = pieces_of(plate);
        ASSERT_EQ(plate_pieces.size(), 1u);
        EXPECT_EQ(plate_pieces[0].source, (Rect2{0, few ? 48.0f : 0.0f, 220, 48}));
        EXPECT_EQ(plate_pieces[0].color, (Color{1.0f, 1.0f, 1.0f, 0.75f}));
        EXPECT_EQ(plate_pieces[0].kind, "plain");
    }

    // Where they were drawn and from where.
    const auto expect = [](const char *id, const char *path, const Rect2 &place, const Rect2 &region) {
        SCOPED_TRACE(path);
        GameScreen screen(id);
        ASSERT_NE(screen.Tree(), nullptr);
        EXPECT_EQ(screen.PlaceOf(path), place);
        EXPECT_EQ(screen.Tree()->Find<TextureRect>(path)->region, region);
    };
    expect("game:town_clock", "town_clock/face", {520, 14, 88, 80}, {0, 0, 88, 80});
    expect("game:town_clock", "town_clock/hand", {564, 54, 22, 40}, {88, 0, 22, 40});
    expect("game:town_pause", "town_pause/caption", {0x100, 0xDC, 0x80, 0x28}, {0, 0, 0x80, 0x28});
    expect("game:map_cursor", "map_cursor/hand", {0, 0, 32, 32}, {0, 0, 32, 32});
    expect("game:part_plate", "part_plate/plate", {320, 240, 220, 48}, {0, 0, 220, 48});
    for (int bar = 0; bar < 3; bar++) {
        const std::array<const char *, 3> paths = {"analysis_headings/collection", "analysis_headings/complete", "analysis_headings/request"};
        expect("game:analysis_headings", paths[bar], {static_cast<float>(bar * 0xB5 + 0x56), 0x14A, 0x7E, 0x50}, {0x80, static_cast<float>(bar * 0x50), 0x7E, 0x50});
    }
}

// The event battle's prompts: every press's button at every size it swells to, past the screen's sides too and before its time; and OK and COOL with the
// sparks, step by step.
TEST(MenuTree, TheShippedEventBattleDrawsWhatRetailDrew) {
    ReadShipped("game.event_battle.json");
    const HeldTextures held{"ebat", "ebat2"};
    game::RetailEventBattle::tex = &game::TexManager.textures[3];
    game::RetailEventBattle::tex2 = &game::TexManager.textures[4];
    const auto was_language = game::LanguageCode;
    GameScreen screen("game:event_battle");
    auto      &values = screen.Values();
    SamePieces same;
    values.Set("has_bar", false);
    values.Set("has_plate", false);
    values.Set("has_ok", false);
    values.Set("sparks", 0.0);
    values.Set("buttons", 1.0);
    for (int buttons = 0; buttons < 0x10000; buttons += buttons < 0x100 ? 0x10 : 0x1000) {
        for (const int x : {-33, -32, 0, 200, 333, 640, 641}) {
            for (const float scale : {1.0f, 1.2f, 1.6f, 2.0f}) {
                for (const bool early : {false, true}) {
                    SCOPED_TRACE(std::format("buttons {:x} x {} scale {} early {}", buttons, x, scale, early));
                    same.Check([&] { game::DrawMenuTree([&](Control &parent) { game::RetailEventBattle::AddButton(parent, buttons, x, 0x140, scale, early); }); },
                               [&] {
                                   game::SetEventBattleButton(values, "buttons.0.", buttons, x, scale, early);
                                   game::DrawGameScreen(screen);
                               });
                    if (HasFatalFailure()) {
                        return;
                    }
                }
            }
        }
    }
    values.Set("buttons", 0.0);
    game::LanguageCode = 1;
    game::RetailEventBattle::OkRect[1] = game::CRect_i_(0, 0xD0, 0x1A, 0x10);
    game::RetailEventBattle::CoolRect[1] = game::CRect_i_(3, 0xE0, 0x33, 0x11);
    for (const int cool : {0, 1}) {
        for (int left = 30; left >= 0; left--) {
            SCOPED_TRACE(std::format("cool {} left {}", cool, left));
            game::RetailEventBattle::ok_draw_cnt = left;
            game::RetailEventBattle::ok_type = cool;
            const int x = 190 - left;
            same.Check([&] { game::DrawMenuTree([&](Control &parent) { game::RetailEventBattle::AddDrawOk(parent, x); }); },
                       [&] {
                           game::SetEventBattleOk(values, x, left, cool != 0 ? game::RetailEventBattle::CoolRect[1] : game::RetailEventBattle::OkRect[1]);
                           game::DrawGameScreen(screen);
                       });
            if (HasFatalFailure()) {
                return;
            }
        }
    }
    game::LanguageCode = was_language;
    EXPECT_GT(same.pieces, 500);
    EXPECT_EQ(same.Pictures(), 2u);
    EXPECT_EQ(screen.PlaceOf("event_battle/bar/back"), (Rect2{0, 320, 640, 32}));
    EXPECT_EQ(screen.PlaceOf("event_battle/bar/mark"), (Rect2{168, 320, 64, 32}));
    EXPECT_EQ(screen.PlaceOf("event_battle/bar/edge"), (Rect2{192, 320, 16, 32}));
}

// A message's speech bubble as it grows, with its tail each side of it and of each shape, and the marks over its text, the choice window's too.
TEST(MenuTree, TheShippedMessageBubbleAndMarksDrawWhatRetailDrew) {
    ReadShipped("game.speech_bubble.json");
    ReadShipped("game.message_marks.json");
    const HeldTextures held{"fukidashibase", "syst04", "gaiji"};
    GameScreen bubble("game:speech_bubble");
    GameScreen marks("game:message_marks");
    SamePieces same;
    const auto mes = std::make_unique<game::ClsMes>();
    mes->edge_alpha = 100;
    int mirrored = 0;
    for (int shape = 0; shape < 4; shape++) {
        for (int step = 1; step <= 20; step++) {
            for (const auto &[x, y, width, height] : {std::tuple{120, 90, 233, 71}, std::tuple{31, 250, 60, 45}, std::tuple{53, 47, 30, 28}, std::tuple{54, 48, 31, 30}, std::tuple{59, 41, 29, 33}, std::tuple{66, 70, 33, 31}}) {
                SCOPED_TRACE(std::format("shape {} step {} at {}", shape, step, x));
                mes->fade = static_cast<float>(step) / 20.0f;
                mes->win_x = x;
                mes->win_y = y;
                mes->win_width = width;
                mes->win_height = height;
                mes->grow_x = 200 - shape * 40;
                mes->grow_y = 130 + shape * 60;
                mes->fukidashi_shape = shape;
                mes->tail_on = shape != 3;
                mes->tail_tip_x = x + width / 2 - shape * 9;
                mes->tail_tip_y = shape == 1 ? y - 30 : y + height + 26;
                mes->tail_left_x = x + width / 2 - 8;
                mes->tail_left_y = y + height / 2;
                mes->tail_right_x = x + width / 2 + 8;
                mes->tail_right_y = y + height / 2;
                mes->SetBubble(bubble.Values());
                // A piece a pixel short is the game's own call's in both, which no canvas sees: the rest are compared.
                for (const char *name : {"top_left", "top", "top_right", "left", "middle", "right", "bottom_left", "bottom", "bottom_right"}) {
                    const std::string is_mirrored = std::string(name) + ".is_mirrored";
                    mirrored += std::get<bool>(*bubble.Values().Get(is_mirrored)) ? 1 : 0;
                    bubble.Values().Set(is_mirrored, false);
                }
                same.Check(
                    [&] {
                        game::DrawMenuTree([&](Control &parent) {
                            for (const auto &[dx, dy, frame] : {std::tuple{-1, -1, 0}, std::tuple{1, -1, 0}, std::tuple{-1, 1, 0}, std::tuple{1, 1, 0}, std::tuple{5, 5, 0}, std::tuple{0, 0, 1}}) {
                                game::RetailMessage::AddMesWin_sub(mes.get(), parent, &game::TexManager.textures[3], dx, dy, frame);
                            }
                        });
                    },
                    [&] { game::DrawGameScreen(bubble); });
                if (HasFatalFailure()) {
                    return;
                }
            }
        }
    }
    EXPECT_GT(mirrored, 0) << "none came out short";

    const auto choice = std::make_unique<game::ClsMes>();
    for (int i = 0; i < 512; i++) {
        SCOPED_TRACE(i);
        const bool  chosen = i % 2 != 0;
        game::ClsMes &drawn = chosen ? *choice : *mes;
        drawn.edge_alpha = i % 7 * 25;
        drawn.page_arrow = i / 2 % 2;
        drawn.end_mark = i / 4 % 2;
        drawn.waiting = i / 8 % 2;
        drawn.cursor_row = i / 16 % 4 - 1;
        drawn.blink = i / 64 * 16;
        drawn.text_no = i % 5;
        drawn.text_len = 3;
        drawn.text_x = 90 + i;
        drawn.text_y = 300 - i / 2;
        drawn.char_width = 10 + i % 3;
        drawn.char_height = 20;
        drawn.text_columns = 7;
        drawn.text_rows = 3;
        drawn.cursor_y = i % 60;
        game::RetailMessage::g_choice_mes = choice.get();
        game::RetailMessage::g_choice_first_row = i % 3;
        game::RetailMessage::g_choice_more_above = i / 3 % 2 != 0;
        game::RetailMessage::g_choice_more_below = i / 5 % 2 != 0;
        game::ClsMesSetChoiceRows(choice.get(), i % 3);
        game::ClsMesSetChoiceScroll(i / 3 % 2 != 0, i / 5 % 2 != 0);
        const int cursor_was = drawn.cursor_y;
        int       eased = 0;
        same.Check(
            [&] {
                game::RetailMessage::Marks(&drawn, 4, -3);
                eased = std::exchange(drawn.cursor_y, cursor_was);
            },
            [&] {
                drawn.SetMarks(marks.Values(), 4, -3);
                game::DrawGameScreen(marks);
            });
        if (HasFatalFailure()) {
            return;
        }
        ASSERT_EQ(drawn.cursor_y, eased);
    }
    game::ClsMesSetChoiceRows(nullptr, 0);
    EXPECT_GT(same.pieces, 1500);
}

// The menus' ring: every icon, chosen and not, as it fades and dims; the manual's pages as they slide, with a picture missing; and a picture over the
// whole screen.
TEST(MenuTree, TheShippedMenuPiecesDrawWhatRetailDrew) {
    for (const char *name : {"game.menu_icon.json", "game.manual_pages.json", "game.full_picture.json", "game.menu_backdrop.json"}) {
        ReadShipped(name);
    }
    const HeldTextures held{"stayframe", "mncursor", "one", "two", "three", "four"};
    struct Globals {
        game::CTexture            *stay = game::StayTex;
        game::MANUAL_MENU_STATE    manual = game::ManualMenu;
        std::array<game::CTexture *, 6> pictures = std::to_array(game::ManualMenuTex);
        ~Globals() {
            game::StayTex = stay;
            game::ManualMenu = manual;
            std::ranges::copy(pictures, game::ManualMenuTex);
        }
    } globals;
    game::StayTex = &game::TexManager.textures[3];
    SamePieces same;
    for (int icon = 0; icon < 14; icon++) {
        for (const int selected : {0, 1}) {
            for (const auto &[bright, alpha] : {std::pair{0x80, 0x80}, std::pair{0x40, 0x80}, std::pair{0x80, 0x1E}}) {
                SCOPED_TRACE(std::format("icon {} selected {} bright {} alpha {}", icon, selected, bright, alpha));
                same.Check([&] { game::RetailMenuPieces::DrawMainMenuIcon(40 - icon, 30 + icon, icon, selected, bright, alpha); },
                           [&] { game::DrawMainMenuIcon(40 - icon, 30 + icon, icon, selected, bright, alpha); });
                if (HasFatalFailure()) {
                    return;
                }
            }
        }
    }
    EXPECT_GE(same.pieces, 14 * 2 * 3) << "the icons at least; their words are the captions' own drawing where there's a font";

    GameScreen pages("game:manual_pages");
    int        most = 0;
    for (int category = 0; category < 4; category++) {
        for (int entry = 0; entry < 5; entry++) {
            game::ManualMenu.category = static_cast<decltype(game::ManualMenu.category)>(category);
            game::ManualMenu.entry = static_cast<decltype(game::ManualMenu.entry)>(entry);
            const int count = std::clamp(game::GetNowManualPartTgaNum(), 0, 6);
            most = std::max(most, count);
            for (const int missing : {-1, 0, 1, 2}) {
                for (int i = 0; i < 6; i++) {
                    game::ManualMenuTex[i] = i == missing || i > 3 ? nullptr : &game::TexManager.textures[5 + i];
                }
                for (int page = 0; page < std::max(count, 1); page++) {
                    for (const int offset : {-page * 0x280, -page * 0x280 + 200, -page * 0x280 - 77}) {
                        SCOPED_TRACE(std::format("entry {} {} missing {} page {} offset {}", category, entry, missing, page, offset));
                        game::ManualMenu.image_page = static_cast<decltype(game::ManualMenu.image_page)>(page);
                        game::ManualMenu.image_offset = static_cast<decltype(game::ManualMenu.image_offset)>(offset);
                        int slid = 0;
                        same.Check(
                            [&] {
                                game::RetailMenuPieces::Pages();
                                slid = game::ManualMenu.image_offset;
                            },
                            [&] {
                                game::SetManualPages(pages.Values(), std::span(game::ManualMenuTex).first(static_cast<std::size_t>(count)), slid, page);
                                game::DrawGameScreen(pages);
                            });
                        if (HasFatalFailure()) {
                            return;
                        }
                    }
                }
            }
        }
    }
    EXPECT_GT(most, 1);
    same.ExpectNames({"stayframe", "mncursor"});

    // What's behind the menus: one picture through the call it's for, the game's steps either side of it.
    GameScreen       backdrop("game:menu_backdrop");
    std::vector<int> order;
    for (const bool plain : {false, true}) {
        ScreenValues &values = backdrop.Values();
        values.Set("is_coloured", !plain);
        values.Set("is_plain", plain);
        values.Set("picture", GamePicture(&game::TexManager.textures[5]));
        values.Set("place", Rect2{0, 330, 260, 118});
        values.Set("region", Rect2{0, 330, 260, 118});
        values.Set("colour", game::MenuGrey(0x40, 0x60));
        RecordingCanvas pieces;
        values.Set("before", ScreenStep{[&](Canvas &, const Color &) { order.push_back(static_cast<int>(pieces.ops.size())); }});
        values.Set("after", ScreenStep{[&](Canvas &, const Color &) { order.push_back(static_cast<int>(pieces.ops.size())); }});
        const game::ScopedTreeCanvas set(pieces);
        game::DrawGameScreen(backdrop);
        ASSERT_EQ(pieces.ops.size(), 1u);
        EXPECT_EQ(pieces.ops[0].kind, plain ? "plain" : "coloured");
        EXPECT_EQ(pieces.ops[0].rect, (Rect2{0, 330, 260, 118}));
        EXPECT_EQ(pieces.ops[0].color, (Color{0.5f, 0.5f, 0.5f, 0.75f}));
    }
    EXPECT_EQ(order, (std::vector<int>{0, 1, 0, 1}));

    RecordingCanvas canvas;
    {
        const game::ScopedTreeCanvas set(canvas);
        game::DrawFullSizePicture(&game::TexManager.textures[5], 0, 0, 0x40);
    }
    ASSERT_EQ(canvas.ops.size(), 1u);
    EXPECT_EQ(canvas.ops[0].rect, (Rect2{0, 0, 640, 480}));
    EXPECT_EQ(canvas.ops[0].source, (Rect2{0, 0, 640, 448}));
    EXPECT_EQ(canvas.ops[0].color.a, 0.5f);
}

// The title, the attract's end and the opening's explanation, as their parts fade.
TEST(MenuTree, TheShippedTitlePiecesDrawWhatRetailDrew) {
    for (const char *name : {"game.title_logo.json", "game.title_rights.json", "game.title_start.json", "game.title_spark.json", "game.attract_title.json", "game.attract_start.json",
                             "game.opening_book.json", "game.opening_words.json", "game.opening_flash.json", "game.opening_still.json", "game.opening_star.json", "game.opening_pause.json",
                             "game.boot_warning.json"}) {
        ReadShipped(name);
    }
    const HeldTextures held{"main", "start", "dc01", "start2", "0519", "0519p"};
    SamePieces         same;
    using game::TitleAlpha;
    using game::TitlePlace;
    for (const int fade : {128, 77, 3, 0}) {
        SCOPED_TRACE(fade);
        same.Check([&] { game::RetailTitle::Logo(fade); }, [&] { game::DrawTitleScene("game:title_logo", {{"alpha", TitleAlpha{fade}}}); });
        same.Check([&] { game::RetailTitle::Rights(fade); }, [&] { game::DrawTitleScene("game:title_rights", {{"place", TitlePlace{0, 362}}, {"alpha", TitleAlpha{fade}}}); });
        same.Check([&] { game::RetailTitle::Start(fade); }, [&] { game::DrawTitleScene("game:title_start", {{"place", TitlePlace{0, 296}}, {"alpha", TitleAlpha{fade}}}); });
        same.Check([&] { game::RetailTitle::Attract(fade); }, [&] { game::DrawTitleScene("game:attract_title", {{"alpha", TitleAlpha{fade}}}); });
        same.Check([&] { game::RetailTitle::AttractStart(fade); }, [&] { game::DrawTitleScene("game:attract_start", {{"alpha", TitleAlpha{fade}}}); });
        same.Check([&] { game::RetailTitle::Words(fade); }, [&] { game::DrawTitleScene("game:opening_words", {{"alpha", TitleAlpha{fade}}}); });
        for (const bool first : {true, false}) {
            same.Check([&] { game::RetailTitle::Book(fade, 128 - fade, fade / 2, 9, 120, first); },
                       [&] {
                           game::DrawTitleScene("game:opening_book", {{"first", TitleAlpha{fade}},
                                                                      {"second", TitleAlpha{128 - fade}},
                                                                      {"one", TitleAlpha{fade / 2}},
                                                                      {"two", TitleAlpha{9}},
                                                                      {"three", TitleAlpha{120}},
                                                                      {"has_stars", first}});
                       });
        }
        if (HasFatalFailure()) {
            return;
        }
    }
    EXPECT_GT(same.pieces, 100);
    EXPECT_EQ(same.Pictures(), 6u);
    same.ExpectNames({"main", "start", "dc01", "start2", "0519", "0519p"});

    // Those given their places and pictures as they're drawn.
    const auto pieces_of = [](std::string_view id, std::initializer_list<game::TitleValue> values) {
        RecordingCanvas              canvas;
        const game::ScopedTreeCanvas set(canvas);
        game::DrawTitleScene(id, values);
        return canvas.ops;
    };
    game::CTexture *picture = &game::TexManager.textures[3];
    const auto      flash = pieces_of("game:opening_flash", {{"place", game::CRect<int>(-20, -30, 400, 400)}, {"alpha", TitleAlpha{64}}});
    ASSERT_EQ(flash.size(), 1u);
    EXPECT_EQ(flash[0].rect, (Rect2{-20, -30, 400, 400}));
    EXPECT_EQ(flash[0].source, (Rect2{0, 0, 128, 128}));
    EXPECT_EQ(flash[0].color.a, 0.5f);
    const auto still = pieces_of("game:opening_still", {{"picture", picture}, {"alpha", TitleAlpha{64}}});
    ASSERT_EQ(still.size(), 1u);
    EXPECT_EQ(still[0].rect, (Rect2{0, 0, 640, 480}));
    EXPECT_EQ(still[0].source, (Rect2{0, 0, 640, 448}));
    EXPECT_EQ(still[0].color.a, 0.5f);
    const auto star = pieces_of("game:opening_star", {{"picture", picture}, {"place", game::CRect<int>(5, 6, 70, 80)}, {"region", game::CRect<int>(1, 2, 30, 40)}, {"alpha", TitleAlpha{300}}});
    ASSERT_EQ(star.size(), 1u);
    EXPECT_EQ(star[0].rect, (Rect2{5, 6, 70, 80}));
    EXPECT_EQ(star[0].source, (Rect2{1, 2, 30, 40}));
    EXPECT_EQ(star[0].color.a, 44.0f / 128.0f) << "its alpha an unsigned char";
    const auto shade = pieces_of("game:opening_pause", {{"has_shade", true}, {"has_caption", false}});
    ASSERT_EQ(shade.size(), 1u);
    EXPECT_EQ(shade[0].rect, (Rect2{0, 0, 640, 480}));
    EXPECT_EQ(shade[0].color, (Color{0.0f, 0.0f, 0.0f, 0.5f}));
    const auto caption = pieces_of("game:opening_pause", {{"has_shade", false}, {"has_caption", true}, {"picture", picture}});
    ASSERT_EQ(caption.size(), 1u);
    EXPECT_EQ(caption[0].rect, (Rect2{256, 160, 128, 128}));
    class game::CSprite light;
    light.Init();
    light.Move();
    const int faded = std::exchange(game::CFade.value, 128);
    std::srand(7);
    RecordingCanvas sparks;
    {
        const game::ScopedTreeCanvas set(sparks);
        light.Draw();
    }
    const int after = std::rand();
    game::CFade.value = faded;
    ASSERT_LE(sparks.ops.size(), 18u);
    ASSERT_GE(sparks.ops.size(), 11u) << "the trail's eleven sparks, the last too, and what of the others isn't at nothing";
    EXPECT_EQ(sparks.ops.back().rect.w, 8.0f);
    EXPECT_EQ(sparks.ops.back().color.a, 10.0f / 128.0f);
    EXPECT_EQ(std::ranges::count_if(sparks.ops, [](const RecordingCanvas::Op &op) { return op.rect.w == 64.0f && op.source == Rect2{0, 0, 64, 64}; }) +
                  std::ranges::count_if(sparks.ops, [](const RecordingCanvas::Op &op) { return op.rect.w < 64.0f && op.source == Rect2{0, 0, 32, 32}; }),
              static_cast<std::ptrdiff_t>(sparks.ops.size()));
    // Five numbers for the glows, three for each of the two sparks at its head, and two for each of the trail's eleven.
    std::srand(7);
    for (int i = 0; i < 5 + 6 + 22; i++) {
        (void)std::rand();
    }
    EXPECT_EQ(std::rand(), after);
    const auto warning = pieces_of("game:boot_warning", {{"picture", picture}});
    ASSERT_EQ(warning.size(), 1u);
    EXPECT_EQ(warning[0].kind, "plain");
    EXPECT_EQ(warning[0].rect, (Rect2{0, 0, 640, 480}));
    EXPECT_EQ(warning[0].source, (Rect2{0, 0, 640, 448}));
}

// The floor select's board: every dungeon's, with few floors and all, its list still and sliding between floors, in languages with wider names; and what
// chooses a floor.
TEST(MenuTree, TheShippedFloorSelectDrawsWhatRetailDrew) {
    ReadShipped("game.floor_select.json");
    const HeldTextures held{"dunenter", "kaisou"};
    game::RetailFloorSelect::DunLogBoard = &game::TexManager.textures[3];
    game::RetailFloorSelect::DunLogBoard2 = &game::TexManager.textures[4];
    const auto were = std::tuple{game::DEnterMenu, game::LanguageCode};
    SamePieces same;
    GameScreen screen("game:floor_select");
    for (int dungeon = 0; dungeon < 7; dungeon++) {
        constexpr std::array<int, 7> floors = {15, 17, 18, 18, 15, 25, 100};
        for (const int count : {1, 4, 7, floors[static_cast<std::size_t>(dungeon)]}) {
            for (int step = 0; step < 24; step++) {
                SCOPED_TRACE(std::format("dungeon {} floors {} step {}", dungeon, count, step));
                game::DUN_ENTER_MENU &menu = game::DEnterMenu;
                game::LanguageCode = 1 + step % 6;
                menu.dungeon = static_cast<decltype(menu.dungeon)>(dungeon);
                menu.floor_count = static_cast<decltype(menu.floor_count)>(count);
                menu.scroll_top = static_cast<decltype(menu.scroll_top)>(std::max(0, std::min(step * 5 % count, count - 5)));
                menu.selected_floor = static_cast<decltype(menu.selected_floor)>(std::min<int>(menu.scroll_top + step % 5, count - 1));
                menu.state = game::DUN_ENTER_SELECT;
                for (int floor = 0; floor < count; floor++) {
                    menu.max_atra[floor] = static_cast<std::remove_reference_t<decltype(menu.max_atra[0])>>(floor % 5);
                    menu.collected_atra[floor] = static_cast<std::remove_reference_t<decltype(menu.collected_atra[0])>>(std::min(floor % 5, step % 4));
                    menu.kills[floor] = static_cast<std::remove_reference_t<decltype(menu.kills[0])>>(floor * floor * (step + 1) % 1000);
                }
                const float list_y = 118.0f - 40.0f * static_cast<float>(menu.scroll_top) + static_cast<float>(step * 7 % 41 - 20);
                const float bar_y = 122.0f + static_cast<float>(step * 3);
                const int   alpha = step % 3 == 0 ? 0x80 : 0x80 - step * 5;
                std::pair<float, float> eased;
                const auto is_bob = [&](int count) { return game::CursorVibeCnt == count; };
                same.Check(
                    [&] {
                        game::CursorVibeCnt = step * 11;
                        menu.list_y = list_y;
                        menu.scroll_bar_y = bar_y;
                        game::RetailFloorSelect::DunEnterBoard(0x46, 0x5A, alpha);
                        game::CursorVibeCnt++;
                        game::RetailFloorSelect::Cursor(alpha);
                        eased = {menu.list_y, menu.scroll_bar_y};
                    },
                    [&] {
                        game::CursorVibeCnt = step * 11;
                        menu.list_y = list_y;
                        menu.scroll_bar_y = bar_y;
                        game::SetFloorSelect(screen.Values(), alpha);
                        game::DrawGameScreen(screen);
                    });
                if (HasFatalFailure()) {
                    return;
                }
                ASSERT_EQ(eased, (std::pair<float, float>{menu.list_y, menu.scroll_bar_y}));
                ASSERT_TRUE(is_bob(step * 11 + 1));
            }
        }
    }
    std::tie(game::DEnterMenu, game::LanguageCode) = were;
    EXPECT_GT(same.pieces, 30000);
    EXPECT_EQ(same.Pictures(), 2u);
    same.ExpectNames({"dunenter", "kaisou"});
}

// The language screen's bands, each where it lies in its picture; and the question before an item dropped with the mouse is thrown away: the mouse's
// areas are the plates drawn.
TEST(MenuTree, TheShippedLanguageScreenAndDiscardQuestionStandWhereTheyDid) {
    for (const char *name : {"game.language_select.json", "game.help_window.json", "game.yes_no.json", "game.cursor_frame.json", "game.cursor_hand.json", "game.discard_question.json"}) {
        ReadShipped(name);
    }
    GameScreen language("game:language_select");
    const auto band = [&](const char *name, const Rect2 &at) {
        const std::string path = std::format("language_select/{}", name);
        EXPECT_EQ(language.PlaceOf(path), at) << name;
        EXPECT_EQ(language.Tree()->Find<TextureRect>(path)->region, at) << name;
        EXPECT_EQ(language.Tree()->Find<TextureRect>(path)->texture_filter, TextureFilter::Linear) << name;
    };
    band("heading", {0x9E, 0, 0x144, 0x5A});
    band("english", {0x9E, 0x5F, 0x144, 0x3C});
    band("french", {0x9E, 0x9C, 0x144, 0x3C});
    band("german", {0x9E, 0xD9, 0x144, 0x3C});
    band("italian", {0x9E, 0x116, 0x144, 0x3C});
    band("spanish", {0x9E, 0x153, 0x144, 0x3C});

    GameScreen question("game:discard_question");
    EXPECT_EQ(question.PlaceOf("discard_question/answers/yes_no/yes"), (Rect2{280, 232, 96, 32}));
    EXPECT_EQ(question.PlaceOf("discard_question/answers/yes_no/no"), (Rect2{280, 260, 96, 32}));
    ASSERT_NE(question.Tree()->Find<Label>("discard_question/question"), nullptr);
    EXPECT_EQ(question.Tree()->Find<Label>("discard_question/question")->Text(), "Throw this item away?");
}

// The battle menu's ring and the Georama menu's icons rest where they did, with the Journal among the latter and without.
TEST(MenuTree, TheShippedMenusIconsRestWhereRetailsDid) {
    for (const char *name : {"game.menu_icon.json", "game.cursor_frame.json", "game.cursor_hand.json", "game.menu_ring.json", "game.georama_menu.json"}) {
        ReadShipped(name);
    }
    GameScreen ring("game:menu_ring");
    for (int icon = 0; icon < 9; icon++) {
        float x = 0.0f;
        float y = 0.0f;
        game::RetailIconPlaces::GetMainRingIconTarget(icon, x, y);
        const Rect2 place = ring.PlaceOf(std::format("menu_ring/places/{}", icon));
        EXPECT_EQ((Vec2{place.x, place.y}), (Vec2{x, y})) << icon;
    }
    GameScreen georama("game:georama_menu");
    for (const int icons : {5, 6}) {
        game::RetailIconPlaces::icon_count = icons;
        const auto rest_x = game::RetailIconPlaces::GetEditMenuIconRestX(icons);
        for (int slot = 0; slot < icons; slot++) {
            SCOPED_TRACE(std::format("{} of {}", slot, icons));
            const Rect2 place = georama.PlaceOf(std::format("georama_menu/{}/{}", icons == 5 ? "places_without_journal" : "places", slot));
            EXPECT_EQ((Vec2{place.x, place.y}), (Vec2{static_cast<float>(rest_x[static_cast<std::size_t>(slot)]), static_cast<float>(slot * 40 + 0x4A)}));
            float x = 0.0f;
            float y = 0.0f;
            game::RetailIconPlaces::IconCursorTarget(slot, x, y);
            EXPECT_EQ((Vec2{place.x - 32.0f, place.y + 2.0f}), (Vec2{x, y})) << "the hand's place beside it";
        }
    }

    // As many icons as are given, the frame and the hand over them only where one is being chosen.
    const HeldTextures held{"stayframe"};
    struct Stay {
        game::CTexture *was = std::exchange(game::StayTex, &game::TexManager.textures[3]);
        ~Stay() { game::StayTex = was; }
    } stay;
    const auto drawn = [&] {
        RecordingCanvas              canvas;
        const game::ScopedTreeCanvas set(canvas);
        game::DrawGameScreen(ring);
        return canvas.ops.size();
    };
    ScreenValues &values = ring.Values();
    values.Set("has_cursor", false);
    values.Set("icons", 0.0);
    EXPECT_EQ(drawn(), 0u);
    for (int i = 0; i < 9; i++) {
        ASSERT_TRUE(game::SetMenuIcon(values, std::format("icons.{}.icon.", i), 10 * i, 20 * i, i, i == 2, 0x80, 0x80));
    }
    values.Set("icons", 9.0);
    const std::size_t icons = drawn();
    EXPECT_GE(icons, 9u);
    SamePieces same;
    same.Check(
        [] {
            for (int i = 0; i < 9; i++) {
                game::RetailMenuPieces::DrawMainMenuIcon(10 * i, 20 * i, i, i == 2, 0x80, 0x80);
            }
        },
        [&] { game::DrawGameScreen(ring); });
    ASSERT_FALSE(HasFatalFailure());
    EXPECT_GE(same.pieces, 9);
    game::SetCursorFrame(values, "cursor.frame.", 50.0f, 60.0f, 120, 34, 0, game::StayTex, 0x80);
    game::SetCursorHand(values, "cursor.hand.", 30, 40, 1, 0x40);
    values.Set("has_cursor", true);
    EXPECT_GT(drawn(), icons + 4) << "the frame's corners and the hand";
}

// A game screen keeps its texts to their values as it draws, and is made again in another language.
TEST(MenuTree, AGameScreensTextsFollowTheirValuesAndTheLanguage) {
    ParseSceneDocument(R"({ "id": "game:test_text", "text": { "gold": "Gold: %1", "plain": "Plain" },
      "root": { "type": "control", "name": "top", "children": [
        { "type": "label", "name": "gold", "text": "gold", "args": ["money"] }, { "type": "label", "name": "plain", "text": "plain" } ] } })");
    GameScreen screen("game:test_text");
    ASSERT_NE(screen.Tree(), nullptr);
    screen.Tree()->Find<Label>("top/gold")->SetText("stale");
    screen.Tree()->Find<Label>("top/plain")->SetText("stale");
    ASSERT_TRUE(screen.Update());
    EXPECT_EQ(screen.Tree()->Find<Label>("top/gold")->Text(), "Gold: 0");
    EXPECT_EQ(screen.Tree()->Find<Label>("top/plain")->Text(), "stale") << "the same tree";
    const auto was = game::LanguageCode;
    game::LanguageCode = was + 1;
    EXPECT_EQ(screen.Tree()->Find<Label>("top/plain")->Text(), "Plain") << "another language: built again";
    game::LanguageCode = was;
}

} // namespace dc::test
