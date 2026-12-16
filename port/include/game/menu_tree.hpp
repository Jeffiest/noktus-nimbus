#pragma once

#include <functional>
#include <span>
#include <string>

#include "rect.hpp"
#include "snd.hpp"
#include "ui/node/control.hpp"
#include "ui/node/game_screen.hpp"
#include "ui/node/render_canvas.hpp"
#include "ui/node/root.hpp"
#include "ui/node/widgets.hpp"

/**
 * Retail's menus' drawing as control trees (docs/UI_FRAMEWORK.md, "Screens on it"): the pieces a screen moved onto the tree is built of,
 * each standing where retail drew its sprite, in the order it drew them.
 */
namespace dc::game {

class CTexture;
struct EDITPARTS_INFO;
struct WEAPON_HAVE;

/**
 * How retail's sprites drawn now would be sampled: as its bilinear switch (setbilinear) is set, for a tree drawn where retail drew straight
 * away; its pictures' own filter, where one is given, still holds.
 */
inline ui::node::TextureFilter RetailFilter() { return PortBilinear() != 0 ? ui::node::TextureFilter::Linear : ui::node::TextureFilter::Nearest; }

/** The game's alpha (0x80 opaque) as a control's. */
inline float MenuAlpha(int alpha) { return static_cast<float>(alpha) / 128.0f; }

/** A grey of the GS's (0x80 as painted) at an alpha, as a control's colour. */
inline ui::node::Color MenuGrey(int level, int alpha) {
    const float value = static_cast<float>(level) / 128.0f;
    return {value, value, value, MenuAlpha(alpha)};
}

/** A corner colour of retail's (a sprite's, the GS's scale) as a control's. */
inline ui::node::Color MenuColour(const spRGBA &colour) {
    return {static_cast<float>(colour.r) / 128.0f, static_cast<float>(colour.g) / 128.0f, static_cast<float>(colour.b) / 128.0f,
            MenuAlpha(colour.a)};
}

/**
 * One of retail's sprites as a control: a region of a texture the game holds drawn into a rectangle as given (some are a row short of
 * their source), white and opaque until the caller says otherwise. One with a source of no size or a negative rectangle (which retail
 * stretches from one texel or mirrors) is kept from drawing, and retail's call draws it in its place with the colour and call given it.
 */
ui::node::TextureRect &AddMenuSprite(ui::node::Control &parent, const CTexture *texture, const CRect_i_ &dest, const CRect_i_ &source);

/**
 * One of retail's sprites drawn through the menus' coloured call (DrawMenu2DSprite with a colour), at the GS's colour and alpha (0x80 as
 * painted), even where the colour is 0x80 (the untinted call's swaps and row cut differ).
 */
ui::node::TextureRect &AddMenuSpriteColoured(ui::node::Control &parent, const CTexture *texture, const CRect_i_ &dest, const CRect_i_ &source,
                                             int r, int g, int b, int alpha);

/** One of retail's sprites drawn through its plain call at an alpha (set2DSprite with an alpha), which the menus' swaps don't take. */
ui::node::TextureRect &AddMenuSpritePlain(ui::node::Control &parent, const CTexture *texture, const CRect_i_ &dest, const CRect_i_ &source, int alpha);

/**
 * Quads made for the 2D layer's own drawing (y in the current target's rows, colours the GS's), from one of the port's pictures, as a
 * batch drawn on the canvas instead: sampled as the picture's binding says.
 */
ui::node::QuadBatch &AddLaidQuads(ui::node::Control &parent, const gfx::TextureBinding &binding, std::span<const gfx::Vertex2D> quads);

/** A texture block made resident where retail made it so, between the draws around it. */
void AddMenuReload(ui::node::Control &parent, int block);

/** Retail's own drawing at this point of the tree (a message window, a 3D model, an effect not yet moved), run as the tree draws. */
void AddMenuDraw(ui::node::Control &parent, std::function<void()> draw);

/**
 * A number in a sprite digit set as DrawMenuNumber draws it with an alpha (its last digit ending at x, `overlap` pixels into each other,
 * cut at top and bottom); gives back where its leftmost digit starts, as DrawMenuNumber does, or 0 with no texture.
 */
int AddMenuNumber(ui::node::Control &parent, int number, int x, int y, const CTexture *texture, const RECT &digits, int overlap, int alpha,
                  int top = 0, int bottom = SCREEN_HEIGHT);

/**
 * A number in a sprite digit set as DrawMenuNumber's coloured form draws it (always through the menus' coloured call, cut at the screen),
 * at a colour of the GS's (0x80 as painted); gives back where its leftmost digit starts.
 */
int AddMenuNumberColoured(ui::node::Control &parent, int number, int x, int y, const CTexture *texture, const RECT &digits, int overlap, int r, int g,
                          int b, int alpha);

/**
 * A rectangle shaded between retail's colours at its corners (DrawMenuColorGradation), a fill's colours as drawn. One of negative size goes
 * to retail's call itself, which draws it mirrored back from its edge.
 */
void AddMenuGradation(ui::node::Control &parent, const CRect_i_ &rect, const spRGBA &top_left, const spRGBA &top_right, const spRGBA &bottom_left,
                      const spRGBA &bottom_right);

/**
 * The values of an item's icon (game:item_icon) at `under` in a screen's, for one placed as a part: drawn at y on the screen, cut at top
 * and bottom. False, setting none, where the item has no icon or it stands outside them: the part is to be hidden.
 */
bool SetItemIcon(ui::node::ScreenValues &values, const std::string &under, int item_no, int y, int top, int bottom, int alpha, int number);

/** The values of game:item_mark at `under` in a screen's: an attachment's number or a sphere's weapon over its icon at y, cut at top and bottom. */
void SetItemMark(ui::node::ScreenValues &values, const std::string &under, int item_no, int y, int top, int bottom, int alpha, int number);

/**
 * The values of a weapon's sockets (game:weapon_sockets) at `under` in a screen's: its holes and what's fitted in them, from x and y as the
 * weapon menu places them, for a part standing at `parent`.
 */
void SetWeaponSockets(ui::node::ScreenValues &values, const std::string &under, int x, int y, WEAPON_HAVE *weapon, int alpha,
                      const ui::node::Rect2 &parent = {});

/**
 * The values of a weapon's pieces in the weapon menu (game:weapon_card), each at `under` in a screen's: its WHp and Abs (game:weapon_gauges), its
 * element and four values with what it's fitted with (game:weapon_values; false for no weapon), the marks of its abilities (game:weapon_options) and
 * of its synthesis (game:weapon_stars), and the board of its three pages (game:weapon_board), beside what building it up to weapon_no would give
 * where `build` is 1.
 */
void SetWeaponGauges(ui::node::ScreenValues &values, const std::string &under, WEAPON_HAVE *weapon, bool equipped, int alpha);
bool SetWeaponValues(ui::node::ScreenValues &values, const std::string &under, WEAPON_HAVE *weapon, int alpha);
void SetWeaponOptions(ui::node::ScreenValues &values, const std::string &under, const WEAPON_HAVE *weapon, int alpha);
void SetWeaponStars(ui::node::ScreenValues &values, const std::string &under, const WEAPON_HAVE *weapon, int alpha);
void SetWeaponBoard(ui::node::ScreenValues &values, const std::string &under, WEAPON_HAVE *weapon, int build, int weapon_no, int alpha);

/**
 * The values of how many Repair and Powerup Powders there are (game:powder_counts) at `under` in a screen's, as far in as the language's names need,
 * which start at `names` on the screen before that.
 */
void SetPowderCounts(ui::node::ScreenValues &values, const std::string &under, ui::node::Vec2 names, int alpha);

/**
 * The values of a menu's icon with its words beside it (game:menu_icon) at `under` in a screen's, at x and y from its parent, which stands at `parent` on
 * the screen: the battle menu's ring's, the Georama menu's and the ending's save screen's; larger where it's the chosen one. `words`, where given, are
 * the port's for it in place of its own. False, setting none, for an icon there's none of.
 */
bool SetMenuIcon(ui::node::ScreenValues &values, const std::string &under, int x, int y, int icon, int selected, int bright, int alpha, std::string words = {},
                 ui::node::Vec2 parent = {});

/** The values of the page arrows (game:page_arrows) at `under` in a screen's, for a part placed at y on the screen; the right one `width` away. */
void SetPageArrows(ui::node::ScreenValues &values, const std::string &under, int y, int width);

/** An item's icon over its shadow, and an attachment's number or a sphere's weapon over it (DrawIconParts), cut at top and bottom. */
void AddIconParts(ui::node::Control &parent, int item_no, int x, int y, int top, int bottom, int alpha, int number);

/**
 * A box filled as MGFillBox fills it: its rectangle as MGFillBox takes it (sixteenths of a pixel, y and height in field rows), a fill's
 * colours as drawn. One of negative size, or not at whole pixels and rows (half field rows), goes to MGFillBox itself.
 */
void AddMenuBox(ui::node::Control &parent, const CRect_i_ &field, unsigned char r, unsigned char g, unsigned char b, unsigned char a);

/**
 * The values of the shared item board's parts, each at `under` in a screen's, for the boards made of them (game:item_board and its like): what they all
 * have, where they stand, their sheet and their fade; the cells (game:board_cells) and the icons over them (game:board_icons), from x and y on the
 * screen for a board at (left, above), cut at top and bottom; the tabs (game:board_tabs), without the page's name over them where `shift` is 1; the
 * villages' (game:village_tabs); the bar (game:board_scroll_bar), whose thumb eases a step; and how much is on it of how much (game:board_count).
 */
void SetBoardPart(ui::node::ScreenValues &values, const std::string &under, int x, int y, const CTexture *texture, int alpha);
void SetBoardCells(ui::node::ScreenValues &values, const std::string &under, int left, int above, int mark, int x, int y, int top, int bottom, CTexture *texture,
                   int alpha);
void SetBoardIcons(ui::node::ScreenValues &values, const std::string &under, int left, int above, int page, int count, int x, int y, int top, int bottom,
                   int alpha);
void SetTabs(ui::node::ScreenValues &values, const std::string &under, int tag, int x, int y, CTexture *texture, int shift, int alpha);
void SetVillageTabs(ui::node::ScreenValues &values, const std::string &under, int tag, int x, int y, int alpha);
void SetBoardScrollBar(ui::node::ScreenValues &values, const std::string &under, int count, int x, int y, int above, float &scroll, int top_row,
                       CTexture *texture, int alpha);
void SetBoardCount(ui::node::ScreenValues &values, const std::string &under, int num, int x, int y, CTexture *texture, int alpha);

/**
 * The values of the Georama parts' page's parts, each at `under` in a screen's: an element's icon at y on the screen (game:element_icon; false for
 * none, or one outside top and bottom, which cut it); how many of a part are built of how many there are (game:build_count); a part of the list,
 * standing at x and y on the screen (game:georama_part; false for none, or one off the screen), which steps the parts' bobs; and the board of elements
 * at x and y, its first row at row_y (game:georama_board), which eases its bar a tick.
 */
bool SetElementIcon(ui::node::ScreenValues &values, const std::string &under, int tip_no, int y, int top, int bottom, int alpha);
void SetBuildCount(ui::node::ScreenValues &values, const std::string &under, const EDITPARTS_INFO &info, int alpha);
bool SetGeoramaPart(ui::node::ScreenValues &values, const std::string &under, int x, int y, int parts_index, int alpha);
void SetGeoramaBoard(ui::node::ScreenValues &values, const std::string &under, int x, int y, int row_y, int page, bool has_elements, int alpha);

/**
 * The values of the rest of the item menu's parts (game:item_menu), each at `under` in a screen's: the active items (game:active_items), theirs
 * at y on the screen; the item board (game:item_board) of one standing at x and y, easing its rows and its bar a tick; the trash can, stepping
 * its throw; the money; an item in the hand, at x and y but for the mouse's, false with none to show; and the arrows to where it may go, false
 * while they're dark, stepping their blink.
 */
void SetActiveItems(ui::node::ScreenValues &values, const std::string &under, int y);
void SetPersonalBoard(ui::node::ScreenValues &values, const std::string &under, int x, int y, int page, int alpha);
void SetItemBoard(ui::node::ScreenValues &values, const std::string &under, int x, int y, int cells_x, int row_y, int page, int alpha);
void SetCommonTrush(ui::node::ScreenValues &values, const std::string &under);
void SetCommonMoneyBoard(ui::node::ScreenValues &values, const std::string &under, int money);
bool SetHeldItem(ui::node::ScreenValues &values, const std::string &under, int x, int y, int offset_x, int offset_y);
bool SetItemTargets(ui::node::ScreenValues &values, const std::string &under, int item_no);

/** What a board of goods has in a cell: an item, and the number or the weapon its icon shows over it. */
struct BoardItem {
    int item_no = -1;
    int number = 0;
};

/**
 * The values of a shop's own board at x and y (what game:shop_board and game:storage_board share: cells, icons, frame and bar), its first row at
 * row_y and its icons from icons_x, of a list `item` answers for; rows_of is what its bar is of. Its tabs, without the page's name over them, are
 * the item board's (game:board_tabs). Eases the bar a tick.
 */
void SetGoodsBoard(ui::node::ScreenValues &values, const std::string &under, int x, int y, int row_y, int icons_x, int cells, int rows_of, float &scroll,
                   int top_row, CTexture *texture, const std::function<BoardItem(int)> &item);
void SetItemTabs(ui::node::ScreenValues &values, const std::string &under, int page, CTexture *texture);

/**
 * The values of the item shop's tickets, at `under` in a screen's: a price tag over a cell at x and y (game:price_tag), in its own colour for what the
 * player sells; the small tickets over a board's cells (game:shop_tickets), the first at x and y, y from `above` on the screen, cut at top and bottom
 * there, where `ticket` gives 1 for the player's, 0 for the shop's and -1 for none; and what a deal comes to (game:shop_balance), in digits of its own
 * for owing and for getting.
 */
void SetPriceTag(ui::node::ScreenValues &values, const std::string &under, bool sold, int money, int x, int y);
void SetShopTickets(ui::node::ScreenValues &values, const std::string &under, int x, int y, int above, int count, int top, int bottom,
                    const std::function<int(int)> &ticket);
void SetShopBalance(ui::node::ScreenValues &values, const std::string &under, int balance);

/** The values of how much is left of how much, "23/31", in the status panels' digits (game:now_and_max), at `under` in a screen's; in the low digits under
 * three tenths. */
void SetNowAndMax(ui::node::ScreenValues &values, const std::string &under, int now, int max);

/** The badge a member's status shows this tick (game:status_badge): which, below 0 for none, and where it has bobbed to from y. Steps the bob. */
struct StatusBadge {
    int icon = -1;
    int y = 0;
};
StatusBadge NextStatusBadge(int y, int chara, int per_member);
void        SetStatusBadge(ui::node::ScreenValues &values, const std::string &under, int icon);

/**
 * The values of the item menu's panel of a party member (game:member_panel): their model, defence, HP, weapon, thirst and status, and the
 * party's tabs, at `under` in a screen's, for a panel and its parts at `places` on the screen. Steps the status badge's bob, so once a tick.
 */
struct MemberPanelPlaces {
    ui::node::Rect2 panel;
    ui::node::Rect2 model; /**< What the member's model is cut to. */
    ui::node::Rect2 name;  /**< Where the first member's name is centred, each next one's a tab further on. */
};
void SetMemberPanel(ui::node::ScreenValues &values, const std::string &under, const MemberPanelPlaces &places, int chara, int alpha);

/**
 * The values of the Allies page's parts (game:allies), each at `under` in a screen's: a member's small gauges beneath their face at x and y on the
 * screen (game:ally_gauges); the chosen member's HP, WHp and water (game:ally_status), which fade with the panel they're on, at `alpha`; and that
 * whole panel, beside their face at x and y (game:ally_panel). Each panel set steps the status badge's bob.
 */
void SetAllyGauges(ui::node::ScreenValues &values, const std::string &under, int x, int y, int chara, int alpha);
void SetAllyStatus(ui::node::ScreenValues &values, const std::string &under, int chara, int alpha);
void SetAllyPanel(ui::node::ScreenValues &values, const std::string &under, float x, float y, int chara, int alpha);

/**
 * The values of the quick change's question of Stand-in Powder (game:stand_in_powder) at `under` in a screen's, at an alpha: the money, and how many
 * powders there are beside the words (its `words` step, the caller's), further right in the languages whose words are longer.
 */
void SetStandInPowder(ui::node::ScreenValues &values, const std::string &under, int money, int count, int alpha);

/**
 * The values of the Escape Powder's plate over the question of leaving a dungeon (game:escape_powder), at an alpha: the money, and how many powders
 * there are beside the words (its `words` step, the caller's); and of a weapon's abilities in the weapon menu (game:weapon_abilities) at `under` in a
 * screen's, from its flags, a row each, the list's middle at its place.
 */
void SetEscapePowder(ui::node::ScreenValues &values, int money, int count, int alpha);
void SetWeaponAbilities(ui::node::ScreenValues &values, const std::string &under, int flags, int count, int x, int y, int alpha);

/**
 * The values of a gauge of the dungeon's HUD (game:hud_gauge) at `under` in a screen's: a frame of `columns` four pixels wide, what's `now` of `most` in
 * its trough in the colour that calls for, and the two numbers after it, at an alpha (past 0x80 as it blinks) and `blink` the left end's of a critical
 * one's; and, where it's a weapon's, `track` pixels of experience and `gained` of them, at a row from the gauge's top.
 */
struct HudGauge {
    bool  life = false;
    float now = 0.0f;
    float most = 0.0f;
    int   shown = 0; /**< The number for now. */
    int   columns = 2;
    int   alpha = 0x80;
    int   blink = 0x80;
    int   track = 0;
    int   gained = 0;
    int   experience_y = 0;
    bool  has_gained = false;
};
void SetHudGauge(ui::node::ScreenValues &values, const std::string &under, const HudGauge &gauge);

/**
 * The canvas retail's trees are drawn on while one is set (DrawMenuTree, ScopedMenuTree): a control's, while it draws the game's text,
 * whose message windows draw as trees. None: each draws on a canvas of its own.
 */
ui::node::Canvas *TreeCanvas();

/** Retail's trees drawn on a canvas while it's in scope; the one before it again after. */
class ScopedTreeCanvas {
public:
    explicit ScopedTreeCanvas(ui::node::Canvas &canvas);
    ScopedTreeCanvas(const ScopedTreeCanvas &) = delete;
    ScopedTreeCanvas &operator=(const ScopedTreeCanvas &) = delete;
    ~ScopedTreeCanvas();

private:
    ui::node::Canvas *m_saved;
};

/**
 * A tree drawn as it goes out of scope, for a function that returns from the middle of its drawing: what it built by then is drawn, as
 * retail had drawn it by then. Declare it after any scope (an anchor, a layer) its drawing is to happen in.
 */
class ScopedMenuTree {
public:
    ScopedMenuTree() = default;
    ScopedMenuTree(const ScopedMenuTree &) = delete;
    ScopedMenuTree &operator=(const ScopedMenuTree &) = delete;
    ~ScopedMenuTree() {
        m_root.Content().texture_filter = RetailFilter();
        m_root.Layout();
        if (ui::node::Canvas *given = TreeCanvas()) {
            m_root.Draw(*given);
            return;
        }
        ui::node::RenderCanvas canvas;
        m_root.Draw(canvas);
    }

    ui::node::Control &Parent() { return m_root.Content(); }

private:
    ui::node::Root m_root;
};

/**
 * Where a piece of the menus' cursor at x and y has bobbed to (CursorVibeCnt's step), in whole pixels. What stands on it keeps its distance,
 * where retail rounded each piece toward zero by itself: a pixel apart at times off the screen's top and left.
 */
ui::node::Vec2 CursorBob(int x, int y);

/**
 * The menus' cursor: the bobbing hand (DrawMenuObjectVibe, or a picture bobbing as it does, DrawObjectVibe), following the mouse's pointer
 * where a screen has taken it, and the orange frame's four corners closing in (DrawMenuWaku), from
 * game:cursor_hand and game:cursor_frame. The hand reads CursorVibeCnt and the frame steps its own count as they're built, so build them
 * where retail drew them.
 */
void AddObjectVibe(ui::node::Control &parent, int x, int y, CTexture *texture, CRect_i_ src_rect, unsigned char alpha, int flag);
void AddMenuObjectVibe(ui::node::Control &parent, int x, int y, int shadow, int icon_u);
void AddMenuWaku(ui::node::Control &parent, float x, float y, int width, int height, int type, CTexture *texture, int alpha);

/** Their values at `under` in a screen's, for one holding them as parts; the frame's steps its count. */
void SetCursorHand(ui::node::ScreenValues &values, const std::string &under, int x, int y, int shadow, int icon_u);
void SetCursorFrame(ui::node::ScreenValues &values, const std::string &under, float x, float y, int width, int height, int type, CTexture *texture,
                    int alpha);

void SetYesNo(ui::node::ScreenValues &values, const std::string &under);

/** The menus' help window (game:help_window), its middle stretched by tiles 16 wide and 22 high (MenuHelpWinDraw). */
void AddMenuHelpWin(ui::node::Control &parent, int x, int y, float width, float height, int alpha);
void SetHelpWindow(ui::node::ScreenValues &values, const std::string &under, int x, int y, float width, float height, int alpha);
/** The same, its middle a size in pixels. */
void SetHelpWindowPixels(ui::node::ScreenValues &values, const std::string &under, int x, int y, int middle_width, int middle_height, int alpha);

/** A message window's frame (game:message_frame), its size in pixels. */
void AddMesStayFrame(ui::node::Control &parent, int x, int y, int width, int height);

/**
 * The values of what the party must throw away (game:overflow_slots), the page shown's, with the message asking for it. False with nothing
 * to throw away. Steps the slots' glow, so once a tick.
 */
bool SetOverflowSlots(ui::node::ScreenValues &values, const std::string &under, const ui::node::Rect2 &text);

/**
 * One of the game's screens from its scene document (ui::node::GameScreen), drawn now where retail drew it: on the trees' canvas where
 * one is set, else on its own, sampled as retail's bilinear switch is set (RetailFilter). Its values are set before.
 */
void DrawGameScreen(ui::node::GameScreen &screen);

/** One of the game's screens at this point of a tree, under the tree's colour; `fill` sets its values as the tree draws it. */
void AddGameScreen(ui::node::Control &parent, ui::node::GameScreen &screen, std::function<void(ui::node::ScreenValues &)> fill);

/** Parts retail drew straight away, built as a tree and drawn now, sampled as retail's bilinear switch is set (RetailFilter). */
template <typename Build>
void DrawMenuTree(Build &&build) {
    ui::node::Root root;
    root.Content().texture_filter = RetailFilter();
    build(root.Content());
    root.Layout();
    if (ui::node::Canvas *given = TreeCanvas()) {
        root.Draw(*given);
        return;
    }
    ui::node::RenderCanvas canvas;
    root.Draw(canvas);
}

} // namespace dc::game
