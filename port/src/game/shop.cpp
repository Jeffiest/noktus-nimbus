#include "shop.hpp"

#include <libvu0.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <print>
#include <utility>

#include "battlemenu.hpp"
#include "camera.hpp"
#include "character.hpp"
#include "clsmes.hpp"
#include "dataalloc.hpp"
#include "dataread.hpp"
#include "editloop.hpp"
#include "gamepad.hpp"
#include "fishing/host.hpp"
#include "item/host.hpp"
#include "itemdata.hpp"
#include "mainselect.hpp"
#include "mathutil.hpp"
#include "memcard.hpp"
#include "menu_draw.hpp"
#include "menu_tree.hpp"
#include "menu_dungeon.hpp"
#include "menu_inventory.hpp"
#include "menu_misc.hpp"
#include "menuetc.hpp"
#include "menuitemstep.hpp"
#include "mglib.hpp"
#include "quest/custom_shop.hpp"
#include "rect.hpp"
#include "savedata.hpp"
#include "shop_menu.hpp"
#include "snd.hpp"
#include "stockitem.hpp"
#include "texture.hpp"
#include "ui/framework/widgets.hpp"
#include "platform/input.hpp"
#include "ui/menu_pointer.hpp"
#include "userstatus.hpp"
#include "weaponlevelup.hpp"

namespace dc::game {

using namespace dc::quest;

namespace {

ui::node::GameScreen &ItemShopScreen() {
    static ui::node::GameScreen screen("game:item_shop");
    return screen;
}

ui::node::GameScreen &StorageScreen() {
    static ui::node::GameScreen screen("game:storage");
    return screen;
}

// A place in the item shop's scene or the storage's.
ui::node::Rect2 ShopPlace(bool item_shop, std::string_view path) {
    return item_shop ? ItemShopScreen().PlaceOf(std::format("item_shop/{}", path)) : StorageScreen().PlaceOf(std::format("storage/{}", path));
}

} // namespace

/** Shared UI state for the charge shop and item shop screens. */
ShopMenuWork ShopMenu;

IHAVEITEM   *ShopHaveItemPt;
WEAPON_HAVE *ShopHaveWepPt;
ATTACH_LIST *ShopHaveAttachPt;

/** Which shop is open. @see ShopKind */
s16 ChargeOrShopFlag;

namespace {

/** Number of goods on each charge shop's board. */
s16 ChargeShopMax[3] = {60, 30, 30};

/** Texture the shop board frame, tags and tickets are drawn from. */
CTexture *ShopBoard;

/** Stock inventory the shop currently open is reading and writing. */
CStockItem *ShopStockPt;

/**
 * State of the fishing prize exchange screen.
 */
struct FishMenuWork {
    s16        tex_block;  /**< Texture block the exchange's textures are entered into. */
    s16        tex_block2; /**< Second texture block lent to the exchange. */
    s16        ready;      /**< Nonzero once the exchange's contents may be drawn. */
    s16        warning;    /**< Which refusal the exchange shows, as an offset from its first refusal message. */
    s32        point;      /**< Fishing points the player has left to spend. */
    s32        cursor_y;   /**< Screen Y of the cursor, eased toward its row. */
    s16        mode;       /**< How the exchange was opened. */
    s16        confirm;    /**< Choice the confirmation window's cursor is on: 0 yes, 1 no. */
    s16        cursor;     /**< Prize the cursor is on. */
    s16        fade_mode;  /**< What the exchange is doing. @see FishExchangeMode */
    s16        top;        /**< Prize the list shows first. */
    u8         unk_1A[6];
    s32        fade_count; /**< Frames the current fade has run for. */
    u_long128 *buffer;     /**< Buffer the exchange's files are read into. */
};

STATIC_ASSERT(sizeof(FishMenuWork) == 0x28);

/** State of the fishing prize exchange screen. */
FishMenuWork FishMenu;

/** Arena the shopkeeper's model and the item shop's board tables are read into. */
CDataAlloc2<1> ShopCashBuffer(-1);

/**
 * Arena the shopkeeper's model data is built in, carved from the menu buffer past ShopCashBuffer.
 */
CDataAlloc2<1> ShopCashBuffer2(-1);

/** The icon being carried between the shop's board and the player's. */
ShopIconMove ShopDataMove;

/** Player status the shop currently open is reading and writing. */
CUserStatus *ShopUserStatusPt;

/** Per-slot state of the charge shop's personal board. */
s32 *ShopBoardInfo;

/** Per-slot state of the personal item board. @see ShopSlotState */
s32 *ItemBoardInfo;

/** Per-slot state of the personal weapon board, indexed by character then slot. */
s32 (*WeaponBoardInfo)[10];

/** Per-slot state of the personal attachment board. */
s32 *AttachBoardInfo;

/** The charge shop's goods list, one entry per personal board slot. */
SHOP_ITEMLIST *ShopListPt;

/** Working copy of the item shop's board, allocated out of the shop's arena. */
SHOP_ITEMLIST *ShopWorkBuf;

/** Screen position of the shop's help window. */
float ShopHelpWinPos[2];

/** Height of the shop's help window. */
float ShopHelpWinH;

/** Width of the shop's help window. */
float ShopHelpWinW;

/**
 * State of the fishing record screen.
 */
struct FishRecordMenuWork {
    s32 cursor;     /**< Rank the cursor is on. */
    s32 top;        /**< Rank the board shows first. */
    s32 mode;       /**< The mode the record view was opened in. */
    s32 fade_mode;  /**< What the record view is doing. @see FishRecordMode */
    s32 fade_count; /**< Frames the current fade has run for. */
    s32 cursor_y;   /**< Screen Y of the cursor, eased toward its row. */
    s32 ready;      /**< Nonzero once the record view's contents may be drawn. */
    s32 tex_block;  /**< Texture block the record view's textures are entered into. */
    s32 tex_block2; /**< Second texture block the record view's textures are entered into. */
};

STATIC_ASSERT(sizeof(FishRecordMenuWork) == 0x24);

/** State of the fishing record screen. */
FishRecordMenuWork FishRecordMenu;

namespace {

// The fish exchange and the fishing records are retail's list boards, moved and drawn with the UI
// framework's widgets: the same pictures in the same places, the same motion and sounds, and the mouse.
// Their scenes say where they are, a row 0x22 apart, five in view.
constexpr int kListRow = 0x22;

ui::node::GameScreen &ExchangeScreen() {
    static ui::node::GameScreen screen("game:fish_exchange");
    return screen;
}

ui::node::GameScreen &RecordsScreen() {
    static ui::node::GameScreen screen("game:fish_records");
    return screen;
}

ui::node::Rect2 ExchangePlace(std::string_view path) { return ExchangeScreen().PlaceOf(std::format("fish_exchange/{}", path)); }
ui::node::Rect2 RecordsPlace(std::string_view path) { return RecordsScreen().PlaceOf(std::format("fish_records/{}", path)); }

ui::Rect WholeRect(const ui::node::Rect2 &at) {
    return ui::Rect(static_cast<int>(at.x), static_cast<int>(at.y), static_cast<int>(at.w), static_cast<int>(at.h));
}

ui::ListCursor g_exchange_list;
ui::ListCursor g_record_list;
ui::MenuHand   g_list_hand;
ui::MenuPointer g_list_pointer;
bool           g_exchange_active = false;
bool           g_record_active = false;

} // namespace

int ChargeSelectKey();

/**
 * Gives the dungeon item pack a player status carries.
 */
ITEM_PACK *ShopUserItemPack(CUserStatus *user_status) {
    return &user_status->item_pack;
}

} // namespace

ITEM_MONEY_ENTRY PriceList[296] = {
    {300,  150 },
    {300,  150 },
    {300,  150 },
    {300,  150 },
    {300,  150 },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {300,  150 },
    {260,  130 },
    {260,  130 },
    {300,  150 },
    {3000, 600 },
    {3000, 600 },
    {3000, 600 },
    {3000, 600 },
    {3000, 600 },
    {3000, 600 },
    {3000, 600 },
    {3000, 600 },
    {3000, 600 },
    {3000, 600 },
    {3000, 600 },
    {3000, 600 },
    {5000, 1000},
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {300,  150 },
    {300,  150 },
    {300,  150 },
    {300,  150 },
    {300,  150 },
    {300,  150 },
    {300,  150 },
    {300,  150 },
    {300,  150 },
    {300,  150 },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {400,  200 },
    {440,  220 },
    {380,  190 },
    {400,  200 },
    {1000, 500 },
    {1000, 500 },
    {1000, 500 },
    {1000, 500 },
    {1000, 500 },
    {1000, 500 },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {10,   5   },
    {30,   15  },
    {60,   30  },
    {20,   10  },
    {130,  65  },
    {300,  150 },
    {80,   40  },
    {120,  60  },
    {100,  50  },
    {300,  150 },
    {60,   30  },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {80,   40  },
    {4,    2   },
    {100,  50  },
    {100,  50  },
    {100,  50  },
    {100,  50  },
    {100,  50  },
    {100,  50  },
    {80,   40  },
    {90,   45  },
    {120,  60  },
    {80,   40  },
    {2,    1   },
    {43,   22  },
    {2,    1   },
    {50,   25  },
    {20,   10  },
    {100,  50  },
    {20,   10  },
    {1000, 500 },
    {100,  50  },
    {800,  400 },
    {800,  400 },
    {500,  250 },
    {200,  100 },
    {2,    1   },
    {500,  250 },
    {300,  150 },
    {450,  225 },
    {400,  200 },
    {420,  210 },
    {380,  190 },
    {2,    1   },
    {1000, 1000},
    {300,  150 },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {400,  200 },
    {400,  200 },
    {400,  200 },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {300,  150 },
    {300,  150 },
    {180,  90  },
    {2,    1   },
    {500,  250 },
    {800,  400 },
    {800,  400 },
    {1000, 500 },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {50,   25  },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {20,   10  },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {300,  75  },
    {500,  125 },
    {2500, 625 },
    {700,  175 },
    {800,  200 },
    {1000, 250 },
    {400,  100 },
    {2000, 500 },
    {3000, 750 },
    {2000, 500 },
    {2400, 600 },
    {500,  125 },
    {3000, 750 },
    {3000, 750 },
    {2,    1   },
    {3000, 750 },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    0   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {800,  200 },
    {920,  230 },
    {2,    1   },
    {900,  225 },
    {990,  248 },
    {2500, 625 },
    {1500, 375 },
    {2,    1   },
    {1000, 250 },
    {2000, 500 },
    {940,  235 },
    {1500, 375 },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {360,  90  },
    {600,  150 },
    {1000, 250 },
    {400,  100 },
    {900,  225 },
    {1000, 250 },
    {1200, 300 },
    {2,    1   },
    {2,    1   },
    {500,  125 },
    {600,  150 },
    {2,    1   },
    {900,  225 },
    {2,    1   },
    {2,    1   },
    {500,  125 },
    {700,  175 },
    {800,  200 },
    {850,  212 },
    {1000, 250 },
    {400,  100 },
    {900,  225 },
    {1500, 375 },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {850,  212 },
    {200,  50  },
    {2,    1   },
    {1000, 250 },
    {2,    1   },
    {2,    1   },
    {400,  100 },
    {700,  175 },
    {600,  150 },
    {720,  180 },
    {800,  200 },
    {1200, 300 },
    {1400, 350 },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {400,  100 },
    {300,  75  },
    {2,    1   },
    {720,  180 },
    {2,    1   },
    {2,    1   },
    {800,  200 },
    {1000, 250 },
    {1200, 300 },
    {1500, 375 },
    {1700, 425 },
    {2000, 500 },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {2,    1   },
    {300,  75  },
    {1800, 450 },
    {800,  200 },
    {1000, 250 },
    {2,    1   },
    {2,    1   },
    {3000, 750 },
    {3200, 800 },
    {3300, 825 },
    {3400, 850 },
    {4000, 1000},
    {5500, 1375},
    {6500, 1625},
    {2,    1   },
    {2,    1   },
    {1500, 375 },
    {3400, 850 },
    {1000, 250 },
};

namespace {

void SetShopTalkMsgPos();

void ItemShopGoodInitialize(int shop_no);

void ShopCancelGoodReturn2();

} // namespace

s16 *GetItemShopList(int shop_no) {
    return PortGetItemShopList(shop_no);
}

void InitShopItemListData(SHOP_ITEMLIST *item_list) {
    if (item_list != nullptr) {
        item_list->item_no = 0;
        memset(&item_list->data, 0, sizeof(item_list->data));
    }
}

void ShopIconMove::IconMoveTarSet(int slot_no, int icon_no, int item_no, MENU_ITEMDATA *item_data, float start_x, float start_y, int to_stock) {
    this->to_stock = to_stock;
    this->item_no = item_no;
    this->slot_no = slot_no;
    this->icon_no = icon_no;
    memcpy(&this->data, item_data, sizeof(this->data));
    this->pos_x = start_x;
    this->pos_y = start_y;
}

int ShopIconMove::IconAutoMove(int item_shop, int force_arrive) {
    if (item_no < ITEM_ATTACH_START) {
        return -1;
    }

    int col_x = icon_no % 5 * 0x28;
    int row_y = icon_no / 5 * 0x28;
    // The slot's place on the board it flies to, as that board stands at the top of its list.
    const ui::node::Rect2 landing = ShopPlace(item_shop != 0, to_stock ? "stock_landing" : "own_landing");
    const int             target_x = col_x + static_cast<int>(landing.x);
    const int             target_y = row_y + static_cast<int>(landing.y);

    pos_x += static_cast<float>(target_x - static_cast<int>(pos_x)) / 4.0f;
    pos_y += static_cast<float>(target_y - static_cast<int>(pos_y)) / 4.0f;

    int arrived = false;

    if (force_arrive || static_cast<float>(abs(static_cast<int>(pos_x - static_cast<float>(target_x)))) < 4.0f) {
        pos_x = target_x;
        arrived++;
    }

    if (force_arrive || static_cast<float>(abs(static_cast<int>(pos_y - static_cast<float>(target_y)))) < 4.0f) {
        pos_y = target_y;
        arrived++;
    }

    if (arrived >= 2) {
        s32 *board_info;

        switch (WhatIsKindofItem(item_no)) {
            case BOARD_PAGE_ITEM:
                if (to_stock) {
                    s16 item = item_no;
                    s16 volume = data.volume;
                    ShopStockPt->SetItemToPos(slot_no, &item, &volume);
                } else {
                    ITEM_PACK *pack = ShopUserItemPack(ShopUserStatusPt);
                    pack->item[slot_no] = item_no;
                    pack->item_vol[slot_no] = data.volume;
                    board_info = &ItemBoardInfo[slot_no];
                }

                break;
            case BOARD_PAGE_ATTACH:
                if (to_stock) {
                    ShopStockPt->SetAttachToPos(slot_no, &data.attach);
                } else {
                    DNG_CONSUMABLE *attach = ShopUserStatusPt->consumable_items;
                    memcpy(&attach[slot_no], &data.attach, sizeof(DNG_CONSUMABLE));
                    attach[slot_no].id = item_no;
                    board_info = &AttachBoardInfo[slot_no];
                }

                break;
            case BOARD_PAGE_WEAPON:
                if (to_stock) {
                    ShopStockPt->SetWepToPos(slot_no, &data.weapon);
                } else {
                    int          chara_no = slot_no / 10;
                    CUserStatus *status = ShopUserStatusPt;
                    WEAPON_HAVE *row = status->chara_weapons[chara_no];
                    WEAPON_HAVE *weapon = &row[slot_no % 10];
                    memcpy(weapon, &data.weapon, sizeof(WEAPON_HAVE));
                    weapon->item_no = item_no;
                    board_info = &WeaponBoardInfo[0][slot_no];
                }

                break;
        }

        if (ChargeOrShopFlag) {
            *board_info = SHOP_SLOT_PLAYER_ITEM;
        }

        spare = -1;
        slot_no = -1;
        icon_no = -1;
        item_no = -1;
        pos_y = 0.0f;
        pos_x = 0.0f;
        memset(&data, 0, sizeof(data));
    }

    return 0;
}

void ShopIconMove::SetIcon(ui::node::ScreenValues &values, const std::string &shown, const std::string &under) const {
    bool flies = item_no >= ITEM_ATTACH_START && ShopMenu.board.page == WhatIsKindofItem(item_no);

    if (flies) {
        int num = 0;

        if (item_no == ITEM_ATTACH_SYNTHESIS_SPHERE) {
            num = data.param[1];
        }

        if (item::AttachmentRoll(item_no) >= 0) {
            num = data.param[item::AttachmentRoll(item_no) + 4];
        }

        values.Set(under + "position", ui::node::Vec2{static_cast<float>(static_cast<int>(pos_x)), static_cast<float>(static_cast<int>(pos_y))});
        flies = SetItemIcon(values, under, item_no, static_cast<int>(pos_y), 0, 0x280, 0x80, num);
    }

    values.Set(shown, flies);
}

namespace {

/**
 * Returns an item's price, buying or selling, from the item table.
 */
s16 GetItemMoney(int item_no, int sell) {
    const ITEM_MONEY_ENTRY *price =
        item_no >= item::kCustomFirst ? item::CustomPrice(item_no) : &PriceList[item_no - ITEM_ATTACH_START];

    if (price == nullptr) {
        return 0;
    }

    if (sell != 0) {
        return price->sell_price;
    }

    return price->buy_price;
}

} // namespace

int ShopNoInput(int *tex_block, int shop_no, int mode) {
    if (shop_no < 0 || shop_no > 200) {
        shop_no = 0;
    }

    if (shop_no < 100) {
        if (shop_no > 20) {
            shop_no = 0;
        }

        InitItemShop2(tex_block, shop_no, mode);
        ChargeOrShopFlag = SHOP_KIND_ITEM;
    } else {
        shop_no -= 100;

        if (shop_no > 5) {
            shop_no = 0;
        }

        InitChargeShop(tex_block, shop_no, mode);
        ChargeOrShopFlag = SHOP_KIND_CHARGE;
    }

    return 1;
}

void InitAllHaveData() {
    InitHaveData(ShopHaveItemPt);
    InitHaveWep(ShopHaveWepPt);
    InitHaveAttach(ShopHaveAttachPt);
    ShopHaveItemPt->slot_state = SHOP_SLOT_EMPTY;
}

// Cross and triangle wait a frame when that frame's press moves the cursor off the stock board (#109).
int CommonShopLoop() {
    int done = 0;

    ShopMenu.key_used = 0;

    switch (ChargeOrShopFlag) {
        case SHOP_KIND_CHARGE:
            done = ChargeShopLoop();
            break;
        case SHOP_KIND_ITEM: {
            int  cursor = ShopMenu.board.cursor;
            bool leaving = ShopMenu.ready != 0 && ShopMenu.talk_mode == SHOP_TALK_NONE && ShopMenu.side == SHOP_SIDE_STOCK &&
                           ((GamePad.Down(PAD_RIGHT) && cursor % 5 == 4) || (GamePad.Down(PAD_DOWN) && cursor >= 25));
            PadHoldDown(leaving ? PAD_CROSS | PAD_TRIANGLE : 0);
            done = ItemShopLoop2();
            PadHoldDown(0);
            break;
        }
    }

    // A custom shop's prices were laid over retail's for this visit.
    if (done != 0) {
        CustomShopEnd();
    }

    return done;
}

namespace {

/**
 * Places, scales and turns the shopkeeper's model for one shop.
 */
void ShopPolySetInit(int shop_kind, int shop_no) {
    float place[2][18][3] = {
        {
         {-7.84f, -15.5f, 0.9f},
         {-7.3f, -9.555f, 0.25f},
         {-7.04f, -21.21f, 1.0f},
         {-7.56f, -18.967f, 1.0f},
         {-7.0f, -14.0f, 1.0f},
         {-7.3359f, -15.818726f, 0.95f},
         {0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f},
         },
        {
         {-7.01f, -17.0f, 0.9f},
         {-7.21f, -7.8f, 0.5f},
         {-7.46f, -19.6f, 1.0f},
         {-8.0665f, -18.923f, 1.0f},
         {-8.0665f, -18.923f, 1.0f},
         {-8.0665f, -18.923f, 1.0f},
         {-8.0665f, -18.923f, 1.0f},
         {-7.0f, -20.5f, 1.0f},
         {-7.5378f, -15.362f, 0.8f},
         {-7.0f, -19.0f, 0.8f},
         {-7.0f, -15.0f, 1.0f},
         {-7.0f, -17.0f, 1.0f},
         {-7.6f, -18.7f, 0.8f},
         {-7.01f, -17.2f, 0.9f},
         {-7.21f, -7.8f, 0.5f},
         {-7.5378f, -18.5f, 0.8f},
         {-7.0f, -17.0f, 1.0f},
         {-7.0f, -17.0f, 1.0f},
         },
    };
    float turn[2][18][4] = {
        {
         {0.005f, 0.26413f, 0.0f, 0.0f},
         {0.05f, 0.249446f, 0.0f, 0.0f},
         {-0.033f, 0.2382f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f, 0.0f},
         },
        {
         {-0.177612f, 0.23744f, 0.0f, 0.0f},
         {-0.177612f, 0.23744f, 0.0f, 0.0f},
         {-0.026733f, 0.251785f, 0.0f, 0.0f},
         {-0.070679f, 0.271298f, -0.02832f, 0.0f},
         {-0.050537f, 0.255213f, 0.0f, 0.0f},
         {-0.026733f, 0.251785f, 0.0f, 0.0f},
         {-0.026733f, 0.251785f, 0.0f, 0.0f},
         {-0.026733f, 0.251785f, 0.0f, 0.0f},
         {-0.026733f, 0.251785f, 0.0f, 0.0f},
         {-0.026733f, 0.251785f, 0.0f, 0.0f},
         {-0.026733f, 0.251785f, 0.0f, 0.0f},
         {-0.026733f, 0.251785f, 0.0f, 0.0f},
         {-0.026733f, 0.251785f, 0.0f, 0.0f},
         {-0.026733f, 0.251785f, 0.0f, 0.0f},
         {-0.026733f, 0.251785f, 0.0f, 0.0f},
         {-0.026733f, 0.251785f, 0.0f, 0.0f},
         {-0.026733f, 0.251785f, 0.0f, 0.0f},
         {0.0f, 0.0f, 0.0f, 0.0f},
         },
    };
    float position[4];
    float scale[4];
    float rotation[4];

    position[0] = place[shop_kind][shop_no][0];
    position[1] = place[shop_kind][shop_no][1];
    position[2] = 1.0f;
    position[3] = 0.0f;

    for (int i = 0; i < 4; i++) {
        scale[i] = place[shop_kind][shop_no][2];
        rotation[i] = turn[shop_kind][shop_no][i];
    }

    position[1] -= 0.5f;
    MenuCharaFrame.SetPosition(position);
    MenuCharaFrame.SetScale(scale);
    MenuCharaFrame.SetRotation(rotation);
}

/**
 * Records the line the shopkeeper is to say and how it is to be shown.
 */
void SetItemShopTalkMode(int talk_mode, int msg_mode) {
    if (talk_mode >= 0) {
        ShopMenu.talk_mode = talk_mode;
    }

    if (msg_mode >= 0) {
        ShopMenu.msg_mode = msg_mode;
    }

    if (ShopMenu.msg_mode == SHOP_MSG_TALKING) {
        CommonMenuMes3.mes_made = -1;
        ShopMenu.msg_no = -1;
    }
}

/**
 * Reports whether an item may be recharged.
 */
int IsEnableCharge(int item_no) {
    int enable = false;

    if (item::KindOf(item_no) == item::Kind::Weapon) {
        int          chara_no = WhoIsWeaponEquip(item_no);
        CUserStatus *status = ShopUserStatusPt;
        WEAPON_HAVE *weapons = status->chara_weapons[chara_no];
        int          default_no = GetDefaultWeaponNo(chara_no);

        for (int i = 0; i < 10; i++) {
            int weapon_no = weapons[i].item_no;

            if (weapon_no == default_no || weapon_no == default_no + 1) {
                enable = true;
                break;
            }
        }

        if (ShopUserStatusPt->party_size - 1 < chara_no) {
            enable = true;
        }

        if (ShopMenu.board.held_equipped_slot >= 0) {
            enable = false;
        }
    } else {
        enable = true;

        // An orphan waits for its definition; selling it would lose it for nothing.
        if (item_no == ITEM_MOON_ORB || item::IsOrphan(item_no)) {
            enable = false;
        }
    }

    return enable;
}

/**
 * Starts a shop menu up: its buffers, its textures, its board mode and the gamepad.
 */
void ShopMenuInit(int *tex_block, int shop_no, int mode) {
    u_long128 *buffer;
    int        limit;

    buffer = BtlMenuBufferSet(mode);
    buffer = MenuCalcBufAlignment(buffer);
    limit = EdMenuBuffer.limit >> 1;
    ShopCashBuffer.base = reinterpret_cast<u_char *>(buffer);
    ShopCashBuffer.limit = limit;
    ShopCashBuffer.used = 0;
    ShopUserStatusPt = SaveData->GetDngStatus();
    ShopMenu.lang = GetMenuLangFlag();
    StartReadBG();
    ShopCashBuffer.Alloc((LoadFileBGMenuData("itemshop.pak", buffer) >> 4) + 0x102);
    ShopMenu.shop_no = shop_no;
    ShopMenu.mode = mode;
    ShopMenu.tex_block = tex_block[0];
    ShopMenu.ready = 0;
    ShopMenu.person_tex_block = tex_block[1];
    ShopMenu.person_state = 1;
    ShopMenu.alpha = 0;
    ShopMenu.side = SHOP_SIDE_PERSONAL;
    InitPersonalBoardMode(ShopUserStatusPt, &ShopMenu.board, PERSONAL_BOARD_ITEM, BOARD_PAGE_ITEM);
    ShopHaveItemPt = &ShopMenu.board.held_item;
    ShopHaveWepPt = &ShopMenu.board.weapon;
    ShopHaveAttachPt = &ShopMenu.board.held_attach;
    ShopMenu.stock_top_row = 0;
    ShopMenu.stock_row_offset = 0;
    ShopMenu.step_count = 0;
    ShopMenu.talk_mode = SHOP_TALK_FADE_IN;
    StayTex = TexManager.GetTexture("stayframe", -1);
    ItemVolumeStep.CheckItemVolume();
    ShopDataMove.spare = -1;
    ShopDataMove.slot_no = -1;
    ShopDataMove.icon_no = -1;
    ShopDataMove.item_no = -1;
    ShopDataMove.pos_y = 0.0f;
    ShopDataMove.pos_x = 0.0f;
    memset(&ShopDataMove.data, 0, sizeof(ShopDataMove.data));
    SetMenuTrushMark(ShopUserItemPack(ShopUserStatusPt));
    GamePad.SetAutoRepeat(PAD_DPAD, 0x1E, 5);
    GamePad.MenuModeOn(0x78);
}

/**
 * Tears a shop menu down: its textures, its messages and the gamepad.
 */
void ShopMenuExit() {
    ITEM_PACK *pack = ShopUserItemPack(ShopUserStatusPt);
    int        i;
    int        j;

    pack->item_count = 0;

    for (i = 0; i < 3; i++) {
        if (pack->quick_item_slot[i] >= ITEM_DUNGEON_START) {
            pack->item_count += static_cast<s8>(pack->quick_item_qty[i]);
        }
    }

    for (j = 0; j < pack->num; j++) {
        if (pack->item[j] >= ITEM_DUNGEON_START) {
            pack->item_count++;
        }
    }

    DeleteMenuTrushMark();
    CommonMenuMes3.auto_pos = MES_POS_NONE;
    AtoraNameMes.rows = 4;
    TexManager.DeleteTextureBlock(ShopMenu.tex_block);
    TexManager.DeleteTextureBlock(ShopMenu.person_tex_block);
    TexManager.CleanUpTextureList();
    GamePad.AutoRepeatOff();
    GamePad.MenuModeOff();
}

} // namespace

void ShopTextureLoadFix() {
    LOADTEXTURE_INFO2 info[3] = {
        {"#frame_imageshop#640#" SCREEN_HEIGHT_STR "#4", 0, 0},
        {nullptr,                                        0, 0},
        {nullptr,                                        0, 0},
    };

    info[0].block_no = ShopMenu.tex_block;
    info[1].block_no = ShopMenu.tex_block;
    BG_READ_INFO *file = GetReadBGFile(0);
    info[1].name = reinterpret_cast<char *>(GetPackFile(reinterpret_cast<u_int *>(file->buffer), "itemshop.img", nullptr));
    TexManager.DeleteTextureBlock(ShopMenu.tex_block);
    TexManager.CleanUpTextureList();
    TexManager.LoadTextureBlockEX(-1, info);
    ShopBoard = TexManager.GetTexture("shopbrd", ShopMenu.tex_block);
    PerBoardTex = TexManager.GetTexture("perbrd", ShopMenu.tex_block);
    WepIcon = TexManager.GetTexture("wepicon", ShopMenu.tex_block);
    ItemIcon = TexManager.GetTexture("itemicon", ShopMenu.tex_block);
    ShopMenu.ready = 1;
    auto *shop_messages = reinterpret_cast<s16 *>(GetPackFile(reinterpret_cast<u_int *>(file->buffer), "itemshop.bin", nullptr));
    auto *keeper_messages = reinterpret_cast<s16 *>(GetPackFile(reinterpret_cast<u_int *>(file->buffer), "shopman.bin", nullptr));
    InitMenuMesSet(MENU_MES_SET_SHOP, shop_messages);
    CommonMenuMes3.SetBuff(keeper_messages);
}

namespace {

/**
 * Draws the fade that covers the shop while it opens and closes.
 */
void ShopFadeoutDraw() {
    int alpha = 0;

    switch (ShopMenu.talk_mode) {
        case SHOP_TALK_FADE_IN:
            alpha = 0x80 - ShopMenu.step_count * 3;
            break;
        case SHOP_TALK_FADE_OUT:
            alpha = ShopMenu.step_count * 3 + 0x40;
            break;
    }

    if (alpha < 0) {
        alpha = 0;
    }

    if (alpha > 0x80) {
        alpha = 0x80;
    }

    FrameImageDraw(0x40, alpha);

    switch (ShopMenu.talk_mode) {
        case SHOP_TALK_NONE:
        case SHOP_TALK_GOODBYE:
            ShopMenu.step_count = 0;
            break;
        default:
            if (ShopMenu.ready != 0) {
                ShopMenu.step_count++;
            }

            break;
    }
}

/**
 * Starts reading a shopkeeper's model in the background.
 */
int ShopPersonReadStart(int shop_kind, int shop_no) {
    char       file_name[76];
    int        size;
    u_long128 *buffer;

    ItemShopGetPacFileName(shop_kind, shop_no, file_name);
    buffer = reinterpret_cast<u_long128 *>(ShopCashBuffer.base + ShopCashBuffer.used * 16);
    buffer = MenuCalcBufAlignment(buffer);
    StartReadBG();

    if (!LoadFileBG(file_name, buffer, &size)) {
        std::println("load is failed");
        return 0;
    }

    ReadBG();
    ShopMenu.person_state = 0;
    return 1;
}

/**
 * Sets the shopkeeper's model direction toward the menu camera.
 */
void ShopMasterVectorSet(int mode);

/**
 * Stores in @p rest how many quadwords of a @p total quadword buffer are left once @p used are taken.
 */
void GetRestSize(int &rest, int total, int used) {
    rest = total - used;
}

/**
 * Builds the shopkeeper's model using the current shop data.
 */
int ShopPersonBuild(int shop_kind, int shop_no) {
    char name[64];
    int  size;

    if (ShopMenu.person_state == 0 && ReadBGSync() != 0) {
        return 0;
    }

    ItemShopGetImgFileName(shop_kind, shop_no, name);
    BG_READ_INFO     *file = GetReadBGFile(0);
    auto             *pack = reinterpret_cast<u_int *>(file->buffer);
    auto             *model_area = reinterpret_cast<u_char *>(pack) + ((file->size >> 4) + 1) * 16;
    LOADTEXTURE_INFO2 texture[3] = {
        {"#frame_menushop_model#640#" SCREEN_HEIGHT_STR "#4", 0, 0},
        {nullptr,                                             0, 0},
        {nullptr,                                             0, 0},
    };
    texture[0].block_no = ShopMenu.person_tex_block;
    texture[1].block_no = ShopMenu.person_tex_block;
    texture[1].name = reinterpret_cast<char *>(GetPackFile(pack, name, &size));
    TexManager.DeleteTextureBlock(ShopMenu.person_tex_block);
    TexManager.LoadTextureBlockEX(-1, texture);
    GetRestSize(size, EdMenuBuffer.limit, ShopCashBuffer.limit);
    int limit = size;
    ShopCashBuffer2.base = model_area;
    ShopCashBuffer2.limit = limit;
    ShopCashBuffer2.used = 0;
    MenuCharaFrame.Initialize();
    MenuCharaFrame.LoadPackData(pack, "info.cfg", &ShopCashBuffer2, &ShopCashBuffer2, nullptr);
    sceVu0FVECTOR position = {-7.0f, -17.0f, 0.0f, 1.0f};
    MenuCharaFrame.SetPosition(position);
    ShopPolySetInit(shop_kind, shop_no);

    if (MenuCharaFrame.frame == nullptr) {
        std::println("Frame is NULL");
        return 0;
    }

    ShopMenu.motion = 3;
    MenuCharaFrame.SetMotion(ShopMenu.motion, 0);
    SetItemShopTalkMode(SHOP_TALK_GREETING, SHOP_MSG_TALKING);
    ShopMenu.idle_count = 0;
    ShopMenu.msg_no = 0;
    ShopMasterVectorSet(0);
    ShopMenu.draw_delay = 0;
    return 2;
}

/**
 * Draws the shopkeeper and points the menu camera at them.
 */
void LocalShopPersonDraw() {
    float ref[4] = {0.0f, 0.0f, -30.0f, 1.0f};
    float pos[4] = {0.0f, 0.0f, 30.0f, 1.0f};

    MenuCamera.SetRef(ref);
    MenuCamera.SetPos(pos);
    ShopMasterVectorSet(0);
    MenuCharaFrame.Step();

    if (ShopMenu.draw_delay < 4) {
        ShopMenu.draw_delay++;
    } else {
        MenuCharaFrame.Draw();
    }
}

/**
 * Draws the shopkeeper.
 */
void ShopPersonDraw(int /*shop_no*/) {
    MenuTextureReload(ShopMenu.person_tex_block);
    MenuPolygonDraw(0x80, LocalShopPersonDraw);
}

/**
 * Turns the shopkeeper's model to face the menu camera.
 */
void ShopMasterVectorSet(int mode) {
    float camera_pos[4];
    float pos[4];
    float rotation[4];
    float offset[4];
    float angle;

    switch (mode) {
        case 0:
            MenuCamera.GetPos(camera_pos);
            break;
        case 1:
            break;
    }

    sceVu0CopyVector(pos, MenuCharaFrame.pos);
    MenuCharaFrame.GetRotation(rotation);
    sceVu0SubVector(offset, pos, camera_pos);
    angle = atan2f(-offset[0], -offset[2]);
    rotation[1] = AngleInterpolate(rotation[1], angle, 0.1f, INTERPOLATE_STEP);
    MenuCharaFrame.SetRotation(rotation);
}

} // namespace

void InitChargeShop(int *tex_block, int shop_no, int mode) {
    int rows;

    if (shop_no >= 100) {
        shop_no -= 100;
    }

    ShopMenuInit(tex_block, shop_no, mode);
    ShopMenu.board.cursor = 0;
    ShopMenu.side = SHOP_SIDE_PERSONAL;
    ShopMenu.cursor_x = (ShopMenu.board.cursor % 5) * 0x28 + 0x154;
    ShopMenu.cursor_y = 120.0f;
    ShopStockPt = SaveData->GetStockItem();
    rows = ChargeShopMax[0] / 5;
    ShopMenu.stock_top_row = 0;
    ShopMenu.stock_y = 0x8A - ShopMenu.stock_top_row * 0x28;
    ShopMenu.stock_scroll = 142.0f + 114.0f * ShopMenu.stock_top_row / rows;
    ShopMenu.stock_row_offset = 0;
    GetMainMenuRightHelpWinLangOffset(ShopHelpWinPos[0], ShopHelpWinPos[1], ShopHelpWinW, ShopHelpWinH);
}

void ChargeShopLimmitCheck() {
    int max = ChargeShopMax[ShopMenu.board.page];
    int top = ShopMenu.stock_top_row;
    int rows = max / 5;
    int last_top = rows - 4;

    if (last_top < 0) {
        last_top = 0;
    }

    int cursor = ShopMenu.board.cursor;

    if (max - 1 < cursor && ShopMenu.side == SHOP_SIDE_STOCK) {
        while (ShopMenu.board.cursor >= max) {
            ShopMenu.board.cursor -= 5;
        }

        ShopMenu.stock_top_row = ShopMenu.board.cursor / 5 - 3;

        if (ShopMenu.stock_top_row < 0) {
            ShopMenu.stock_top_row = 0;
        }

        ShopMenu.stock_y = 0x8A - ShopMenu.stock_top_row * 0x28;

        if (rows <= 0) {
            rows = 4;
        }

        ShopMenu.stock_scroll = 142.0f + 114.0f * ShopMenu.stock_top_row / rows;
        return;
    }

    if (last_top < top) {
        while (last_top < ShopMenu.stock_top_row) {
            ShopMenu.stock_top_row--;
        }

        ShopMenu.stock_y = 0x8A - ShopMenu.stock_top_row * 0x28;
        ShopMenu.stock_scroll = 142.0f + 114.0f * ShopMenu.stock_top_row / rows;
    }
}

namespace {

void ExitChargeShop() {
    ShopMenuExit();
}

} // namespace

int ChargeShopLoop() {
    int done;

    ReadBG();
    done = ChargeShopKey();
    DrawChargeShop();

    if (done) {
        ExitChargeShop();
    }

    return done;
}

namespace {

void ShopDataMoveClear() {
    ShopDataMove.spare = -1;
    ShopDataMove.slot_no = -1;
    ShopDataMove.icon_no = -1;
    ShopDataMove.item_no = -1;
    ShopDataMove.pos_y = 0.0f;
    ShopDataMove.pos_x = 0.0f;
    memset(&ShopDataMove.data, 0, sizeof(WEAPON_HAVE));
}

void ShopDataMoveFinish() {
    if (ShopDataMove.icon_no >= 0) {
        ShopDataMove.IconAutoMove(ChargeOrShopFlag, 1);
        ShopDataMoveClear();
    }
}

WEAPON_HAVE *ShopWeaponRow(CUserStatus *status, int chara) {
    return status->chara_weapons[chara];
}

} // namespace

int ChargeShopKey() {
    int           result = 0;
    MENU_ITEMDATA record;
    MENU_ITEMDATA stock;
    MENU_ITEMDATA weapon;
    ATTACH_LIST   attach;

    if (ShopMenu.ready == 0) {
        if (ReadBGSync() == 0) {
            ShopTextureLoadFix();
            std::println("Model Read Start");
            ShopPersonReadStart(SHOP_KIND_CHARGE, ShopMenu.shop_no);
        }
    } else {
        switch (ShopMenu.talk_mode) {
            case SHOP_TALK_FADE_IN:
                ShopMenu.alpha += 8;

                if (ShopMenu.alpha >= 0x80) {
                    ShopMenu.alpha = 0x80;
                }

                if (ShopMenu.step_count > 20 && ShopMenu.ready != 0 && ShopMenu.alpha >= 0x80) {
                    ShopMenu.talk_mode = SHOP_TALK_NONE;
                }

                break;
            case SHOP_TALK_FADE_OUT:
                ShopMenu.alpha -= 8;

                if (ShopMenu.alpha <= 0) {
                    ShopMenu.alpha = 0;
                }

                if (ShopMenu.step_count > 26 && ShopMenu.alpha <= 0) {
                    result = 1;
                }

                break;
            case SHOP_TALK_GREETING:
                CommonMenuMes3.page_arrow = true;

                if (GamePad.Down(PAD_DPAD) != 0 || GamePad.AllOn() != 0) {
                    ShopMenu.talk_mode = SHOP_TALK_NONE;
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                    CommonMenuMes3.page_arrow = false;
                }

                break;
            case SHOP_TALK_STOCK_FULL:
                CommonMenuMes3.page_arrow = true;

                if (GamePad.Down(PAD_DPAD) != 0) {
                    ShopMenu.talk_mode = SHOP_TALK_NONE;
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                    CommonMenuMes3.page_arrow = false;
                }
            case SHOP_TALK_CANNOT_CHARGE:
            case SHOP_TALK_INVENTORY_OVERFLOW:
                CommonMenuMes3.page_arrow = true;

                if (GamePad.Down(PAD_CIRCLE | PAD_CROSS) != 0) {
                    SetItemShopTalkMode(SHOP_TALK_NONE, SHOP_MSG_IDLE);
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                    CommonMenuMes3.page_arrow = false;
                }

                break;
            case SHOP_TALK_CHARGE_PUT_PROMPT:
                if (GamePad.Down(PAD_CIRCLE) != 0) {
                    ShopMenu.talk_mode = SHOP_TALK_NONE;
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                } else if (GamePad.Down(PAD_TRIANGLE | PAD_CROSS) != 0) {
                    ShopDataMoveFinish();
                    int space = ShopStockPt->GetNowModeSpace(ShopMenu.board.page);
                    int icon = space - ShopMenu.stock_top_row * 5;
                    s16 cursor = ShopMenu.board.cursor;
                    int item_no;

                    switch (ShopMenu.board.page) {
                        case BOARD_PAGE_ITEM: {
                            ITEM_PACK *pack = &ShopUserStatusPt->item_pack;
                            item_no = pack->item[cursor];
                            record.volume = pack->item_vol[cursor];
                            std::println("charge vol = {}", record.volume);
                            pack->item[cursor] = -1;
                            pack->item_vol[cursor] = 0;
                            break;
                        }
                        case BOARD_PAGE_ATTACH: {
                            ATTACH_LIST *list = &(reinterpret_cast<ATTACH_LIST *>(ShopUserStatusPt->consumable_items))[cursor];
                            item_no = list->item_no;
                            memcpy(&record, list, sizeof(ATTACH_LIST));
                            memset(list, 0, sizeof(ATTACH_LIST));
                            break;
                        }
                        case BOARD_PAGE_WEAPON: {
                            WEAPON_HAVE *have = &ShopWeaponRow(ShopUserStatusPt, cursor / 10)[cursor % 10];
                            item_no = have->item_no;
                            memcpy(&record, have, sizeof(WEAPON_HAVE));
                            memset(have, 0, sizeof(WEAPON_HAVE));
                            break;
                        }
                    }

                    int row = ShopMenu.board.cursor / 5 - ShopMenu.board.top_row;
                    const ui::node::Rect2 from = ShopPlace(false, "own_start");
                    int                   x = ShopMenu.board.cursor % 5 * 0x28 + static_cast<int>(from.x);
                    int                   y = row * 0x28 + static_cast<int>(from.y);
                    ShopDataMove.IconMoveTarSet(space, icon, item_no, &record, x, y, 1);

                    if (icon < 0 || icon >= 20) {
                        ShopDataMove.IconAutoMove(ChargeOrShopFlag, 1);
                        ShopDataMoveClear();
                    }

                    SetItemShopTalkMode(SHOP_TALK_NONE, SHOP_MSG_IDLE);
                    ComMenuSePlay(MENU_SOUND_CONFIRM);
                }

                break;
            case SHOP_TALK_CHARGE_TAKE_PROMPT:
                if (GamePad.Down(PAD_TRIANGLE | PAD_CROSS) != 0) {
                    int page;
                    s16 stock_item;
                    s16 volume;
                    ShopDataMoveFinish();
                    stock_item = 0;
                    memset(&stock, 0, sizeof(stock));

                    switch (ShopMenu.board.page) {
                        case BOARD_PAGE_ITEM:
                            volume = 0;
                            ShopStockPt->SetItemToPos(ShopMenu.board.cursor, &stock_item, &volume);
                            stock.volume = volume;
                            break;
                        case BOARD_PAGE_ATTACH:
                            ShopStockPt->SetAttachToPos(ShopMenu.board.cursor, &stock.attach);
                            stock_item = stock.attach.item_no;
                            break;
                        case BOARD_PAGE_WEAPON:
                            ShopStockPt->SetWepToPos(ShopMenu.board.cursor, &stock.weapon);
                            stock_item = stock.weapon.item_no;
                            break;
                    }

                    int space = GetBoardSpace(stock_item, &page);
                    int icon = space - ShopMenu.board.top_row * 5;
                    int row = ShopMenu.board.cursor / 5 - ShopMenu.stock_top_row;
                    const ui::node::Rect2 from = ShopPlace(false, "stock_start");
                    int                   x = ShopMenu.board.cursor % 5 * 0x28 + static_cast<int>(from.x);
                    int                   y = row * 0x28 + static_cast<int>(from.y);
                    ShopDataMove.IconMoveTarSet(space, icon, stock_item, &stock, x, y, 0);

                    if (icon < 0 || icon >= 20) {
                        ShopDataMove.IconAutoMove(ChargeOrShopFlag, 1);
                        ShopDataMoveClear();
                    }

                    SetItemShopTalkMode(SHOP_TALK_NONE, SHOP_MSG_IDLE);
                    ComMenuSePlay(MENU_SOUND_CONFIRM);
                } else if (GamePad.Down(PAD_CIRCLE) != 0) {
                    ShopMenu.talk_mode = SHOP_TALK_NONE;
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                }

                break;
            case SHOP_TALK_GOODBYE:
                CommonMenuMes3.page_arrow = true;

                if (GamePad.Down(PAD_CIRCLE | PAD_CROSS) != 0) {
                    ShopMenu.talk_mode = SHOP_TALK_FADE_OUT;
                    ShopMenu.step_count = 0;
                    CommonMenuMes3.page_arrow = false;
                    ComMenuSePlay(MENU_SOUND_CONFIRM);
                }

                break;
            case SHOP_TALK_LEAVE_PROMPT:
                CommonMenuMes3.page_arrow = false;

                if (GamePad.Down(PAD_CROSS) != 0) {
                    SetItemShopTalkMode(SHOP_TALK_NONE, SHOP_MSG_IDLE);
                    ComMenuSePlay(MENU_SOUND_CONFIRM);
                    CommonMenuMes3.page_arrow = false;
                } else if (GamePad.Down(PAD_CIRCLE) != 0) {
                    SetItemShopTalkMode(SHOP_TALK_GOODBYE, SHOP_MSG_TALKING);
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                    CommonMenuMes3.page_arrow = false;
                }

                break;
            case SHOP_TALK_NONE: {
                if (ShopMenu.person_state == 0) {
                    ShopMenu.person_state = ShopPersonBuild(SHOP_KIND_CHARGE, ShopMenu.shop_no);
                }

                int page = ShopMenu.board.page;
                int cursor = ShopMenu.board.cursor;
                int board_exit = 0;

                switch (ShopMenu.side) {
                    case SHOP_SIDE_STOCK:
                        board_exit = ChargeSelectKey();
                        break;
                    case SHOP_SIDE_PERSONAL:
                        if (ShopHaveItemPt->item_no < ITEM_ATTACH_START) {
                            BoardModeChangeKey();
                            PersonalBoardLimmitCheck();
                            ChargeShopLimmitCheck();
                        }

                        board_exit = PersonalBoardKeySub();

                        if (board_exit == 0 && GamePad.Down(PAD_CROSS) != 0) {
                            s16             held = ShopHaveItemPt->item_no;
                            PERSONAL_BOARD *board = &ShopMenu.board;

                            switch (board->cursor_area) {
                                case PERSONAL_BOARD_AREA_TRASH: {
                                    if (held < ITEM_ATTACH_START) {
                                        ComMenuSePlay(MENU_SOUND_REFUSE);
                                    } else {
                                        if (IsEnableTrushThrow(held) != 0) {
                                            board->trash_anim = 1;
                                            board->trash_frame = 0;
                                            InitAllHaveData();
                                        }

                                        ComMenuSePlay(MENU_SOUND_REFUSE);
                                    }

                                    break;
                                }
                                case PERSONAL_BOARD_AREA_CELLS:
                                    if (PersonalBoardItemGetorSwap(ShopMenu.board.cursor) != 0) {
                                        if (ShopHaveItemPt->item_no >= ITEM_ATTACH_START) {
                                            ShopHaveItemPt->slot_state = SHOP_SLOT_SHOP_GOOD;
                                        } else {
                                            InitAllHaveData();
                                            ShopMenu.board.held_equipped_slot = -1;
                                        }

                                        ComMenuSePlay(MENU_SOUND_CONFIRM);
                                    } else {
                                        ComMenuSePlay(MENU_SOUND_REFUSE);
                                    }

                                    break;
                            }
                        } else if (board_exit == 0 && GamePad.Down(PAD_SQUARE) != 0) {
                            switch (ShopMenu.board.page) {
                                case BOARD_PAGE_ITEM:
                                    SeitonItemBoard(&ShopUserStatusPt->item_pack);
                                    SetMenuTrushMark(&ShopUserStatusPt->item_pack);
                                    break;
                                case BOARD_PAGE_ATTACH:
                                    SeitonAttachBoard(reinterpret_cast<ATTACH_LIST *>(ShopUserStatusPt->consumable_items));
                                    break;
                            }

                            ComMenuSePlay(MENU_SOUND_CONFIRM);
                        } else if (board_exit == 0 && GamePad.Down(PAD_TRIANGLE) != 0) {
                            int enable = true;

                            if (ShopMenu.board.cursor_area == PERSONAL_BOARD_AREA_TRASH) {
                                ComMenuSePlay(MENU_SOUND_REFUSE);
                            } else if (ShopHaveItemPt->item_no >= ITEM_ATTACH_START) {
                                ComMenuSePlay(MENU_SOUND_REFUSE);
                            } else {
                                s16 target = SearchBoardNowPosItemExist(ShopMenu.board.page, ShopMenu.board.cursor);

                                switch (ShopMenu.board.page) {
                                    case BOARD_PAGE_ITEM:
                                    case BOARD_PAGE_ATTACH:
                                        break;
                                    case BOARD_PAGE_WEAPON: {
                                        int owner = WhoIsWeaponEquip(target);

                                        if (target < ITEM_WEAPON_START) {
                                            ComMenuSePlay(MENU_SOUND_REFUSE);
                                        } else {
                                            if (owner == IsDefaultWeapon(target)) {
                                                SetItemShopTalkMode(SHOP_TALK_CANNOT_CHARGE, SHOP_MSG_TALKING);
                                                enable = false;
                                            }

                                            s8 slot = ShopUserStatusPt->equipped_weapon_slot[owner];

                                            if (ShopMenu.board.cursor % 10 == slot) {
                                                SetItemShopTalkMode(SHOP_TALK_CANNOT_CHARGE, SHOP_MSG_TALKING);
                                                enable = false;
                                            }
                                        }

                                        break;
                                    }
                                }

                                if (enable != 0) {
                                    enable = IsEnableCharge(target);

                                    if (enable == 0) {
                                        SetItemShopTalkMode(SHOP_TALK_CANNOT_CHARGE, SHOP_MSG_TALKING);
                                    }
                                }

                                if (ShopStockPt->GetNowModeSpace(ShopMenu.board.page) < 0) {
                                    enable = false;
                                    SetItemShopTalkMode(SHOP_TALK_STOCK_FULL, SHOP_MSG_TALKING);
                                }

                                if (target < ITEM_ATTACH_START) {
                                    SetItemShopTalkMode(SHOP_TALK_NONE, SHOP_MSG_IDLE);
                                    enable = false;
                                }

                                if (enable != 0) {
                                    ShopMenu.talk_mode = SHOP_TALK_CHARGE_PUT_PROMPT;
                                    ComMenuSePlay(MENU_SOUND_CONFIRM);
                                } else {
                                    ComMenuSePlay(MENU_SOUND_REFUSE);
                                }
                            }
                        }

                        break;
                }

                if (GamePad.Down(PAD_CIRCLE) != 0) {
                    ComMenuSePlay(MENU_SOUND_REFUSE);

                    if (ShopHaveItemPt->item_no < ITEM_ATTACH_START) {
                        SetItemShopTalkMode(SHOP_TALK_LEAVE_PROMPT, SHOP_MSG_TALKING);
                    } else {
                        switch (ShopHaveItemPt->slot_state) {
                            case SHOP_SLOT_SHOP_GOOD:
                                PersonalBoardItemCancel();
                                break;
                            case SHOP_SLOT_EMPTY:
                                switch (ShopHaveItemPt->from_page) {
                                    case BOARD_PAGE_ITEM:
                                        ShopStockPt->SetItemToPos(ShopHaveItemPt->from_slot, &ShopHaveItemPt->item_no, &ShopHaveItemPt->volume);
                                        break;
                                    case BOARD_PAGE_WEAPON: {
                                        ShopStockPt->GetWeaponInfo(ShopHaveItemPt->from_slot, &weapon.weapon);
                                        s16 stock_item = weapon.weapon.item_no;
                                        ShopStockPt->SetWepToPos(ShopHaveItemPt->from_slot, ShopHaveWepPt);
                                        ShopHaveItemPt->item_no = stock_item;
                                        break;
                                    }
                                    case BOARD_PAGE_ATTACH: {
                                        ShopStockPt->GetAttachInfo(ShopHaveItemPt->from_slot, &attach);
                                        s16 stock_item = attach.item_no;
                                        ShopStockPt->SetAttachToPos(ShopHaveItemPt->from_slot, ShopHaveAttachPt);
                                        ShopHaveItemPt->item_no = stock_item;
                                        break;
                                    }
                                }

                                if (ShopHaveItemPt->item_no < ITEM_ATTACH_START) {
                                    InitAllHaveData();
                                }

                                break;
                        }
                    }
                }

                // Debug shortcut: raises or lowers the party's Gilda.
                if (DebugMode) {
                    int step;
                    int money = ShopUserStatusPt->money;

                    step = 0;

                    if (GamePad.On2(PAD_UP) && money < 9999) {
                        step++;
                    }

                    if (GamePad.On2(PAD_DOWN) && 0 < money) {
                        step--;
                    }

                    CUserStatus *status = ShopUserStatusPt;
                    int          total = status->money + step;

                    if (total >= 0xFFFF) {
                        status->money = 0xFFFF;
                    } else {
                        status->money = total;
                    }
                }

                switch (board_exit) {
                    case 0:
                        break;
                    case 1:
                        ShopMenu.side = SHOP_SIDE_STOCK;
                        ShopMenu.board.cursor = (ShopMenu.stock_top_row + (ShopMenu.board.cursor / 5 - ShopMenu.board.top_row)) * 5 + 4;
                        break;
                }

                if (cursor != ShopMenu.board.cursor || page != ShopMenu.board.page) {
                    int max = ChargeShopMax[ShopMenu.board.page];
                    int top = ShopMenu.stock_top_row;
                    int rows = max / 5;
                    int last_top = rows - 4;

                    if (last_top < 0) {
                        last_top = 0;
                    }

                    if (last_top < top) {
                        ShopMenu.stock_top_row = ShopMenu.board.cursor / 5 - 3;

                        if (ShopMenu.stock_top_row < 0) {
                            ShopMenu.stock_top_row = 0;
                        }

                        ShopMenu.stock_y = 0x8A - ShopMenu.stock_top_row * 0x28;

                        if (rows <= 0) {
                            rows = 4;
                        }

                        ShopMenu.stock_scroll = 142.0f + 114.0f * ShopMenu.stock_top_row / rows;
                    }

                    ComMenuSePlay(MENU_SOUND_CURSOR);
                }

                break;
            }
        }

        int mes_no = 0;
        int item = 0;
        int value = 0;
        int name_mes = -1;
        int cursor = ShopMenu.board.cursor;

        if (ShopHaveItemPt->item_no >= ITEM_ATTACH_START) {
            item = ShopHaveItemPt->item_no;
            COM_ITEM_INFO *info = GetCommonItemInfo(item);
            mes_no = info != nullptr ? info->msg + 500 : mes_no;
            value = GetAttachVolumeForMsg(ShopHaveAttachPt);

            if (ShopHaveItemPt->item_no == ITEM_ATTACH_SYNTHESIS_SPHERE) {
                name_mes = ShopHaveAttachPt->sphere_weapon_no + 100;
            }
        }

        switch (ShopMenu.side) {
            case SHOP_SIDE_STOCK:
                switch (ShopMenu.board.page) {
                    case BOARD_PAGE_ITEM:
                        item = ShopStockPt->dungeon_items[cursor];
                        break;
                    case BOARD_PAGE_WEAPON: {
                        COM_ITEM_INFO *info = GetCommonItemInfo(ShopStockPt->weapons[cursor].item_no);

                        if (info != nullptr) {
                            item = info->msg;
                        } else {
                            item = -1;
                        }

                        if (item::KindOf(item) == item::Kind::Weapon) {
                            value = ShopStockPt->weapons[cursor].level;
                        }

                        break;
                    }
                    case BOARD_PAGE_ATTACH:
                        item = ShopStockPt->attachments[cursor].item_no;

                        if (item >= ITEM_ATTACH_START) {
                            mes_no = item + 500;
                            value = GetAttachVolumeForMsg(&ShopStockPt->attachments[cursor]);

                            if (item == ITEM_ATTACH_SYNTHESIS_SPHERE) {
                                name_mes = ShopStockPt->attachments[cursor].sphere_weapon_no + 100;
                            }
                        }

                        break;
                }

                break;
            case SHOP_SIDE_PERSONAL:
                switch (ShopMenu.board.page) {
                    case BOARD_PAGE_ITEM: {
                        ITEM_PACK *pack = &ShopUserStatusPt->item_pack;
                        item = pack->item[cursor];

                        if (item >= ITEM_DUNGEON_START) {
                            mes_no = item + 500;
                        }

                        break;
                    }
                    case BOARD_PAGE_WEAPON: {
                        CUserStatus   *status = ShopUserStatusPt;
                        WEAPON_HAVE   *row = status->chara_weapons[cursor / 10];
                        WEAPON_HAVE   *have = &row[cursor % 10];
                        COM_ITEM_INFO *info = GetCommonItemInfo(have->item_no);

                        if (info != nullptr) {
                            item = info->msg;
                        } else {
                            item = -1;
                        }

                        if (item >= 0) {
                            mes_no = item + 500;
                            value = have->level;
                        }

                        break;
                    }
                    case BOARD_PAGE_ATTACH: {
                        ATTACH_LIST *list = &(reinterpret_cast<ATTACH_LIST *>(ShopUserStatusPt->consumable_items))[cursor];
                        item = list->item_no;

                        if (item >= ITEM_ATTACH_START) {
                            mes_no = item + 500;
                            value = GetAttachVolumeForMsg(list);

                            if (item == ITEM_ATTACH_SYNTHESIS_SPHERE) {
                                name_mes = list->sphere_weapon_no + 100;
                            }
                        }

                        break;
                    }
                }

                if (ShopMenu.board.cursor_area == PERSONAL_BOARD_AREA_TRASH) {
                    mes_no = 1000;
                }

                break;
        }

        if (item > 0) {
            mes_no = item + 500;
        }

        if (CommonMenuMes2.mes_made != mes_no || (name_mes > 0 && CommonMenuMes2.mes_no[0] != name_mes) || CommonMenuMes2.value != value) {
            CommonMenuMes2.value_signed = true;
            CommonMenuMes2.value = value;

            if (name_mes > 0) {
                CommonMenuMes2.mes_no[0] = name_mes;
            }

            if (mes_no <= 500) {
                mes_no = 0;
            }

            std::println("msgno = {}", mes_no);
            CommonMenuMes2.mes_made = -1;
            CommonMenuMes2.MakeMesWin(mes_no);
        }
    }

    return result;
}

namespace {

/**
 * Moves the cursor across the recharge shop's list.
 */
int ChargeSelectKey() {
    if (ShopHaveItemPt->item_no < ITEM_ATTACH_START && BoardModeChangeKey()) {
        PersonalBoardLimmitCheck();
        ChargeShopLimmitCheck();
    }

    int count = ChargeShopMax[ShopMenu.board.page];

    if (GamePad.Down(PAD_UP)) {
        ShopMenu.board.cursor -= 5;

        if (ShopMenu.board.cursor < 0) {
            ShopMenu.board.cursor += 5;
        }

        if (ShopMenu.board.cursor / 5 < ShopMenu.stock_top_row) {
            ShopMenu.stock_top_row--;
        }
    }

    if (GamePad.Down(PAD_DOWN)) {
        if (ShopMenu.board.cursor < count - 5) {
            ShopMenu.board.cursor += 5;
        }

        if (ShopMenu.stock_top_row + 3 < ShopMenu.board.cursor / 5) {
            ShopMenu.stock_top_row++;
        }
    }

    if (GamePad.Down(PAD_LEFT) && ShopMenu.board.cursor % 5 != 0) {
        ShopMenu.board.cursor--;
    }

    if (GamePad.Down(PAD_RIGHT)) {
        if (ShopMenu.board.cursor % 5 == 4) {
            ShopMenu.side = SHOP_SIDE_PERSONAL;
            ShopMenu.board.cursor = (ShopMenu.board.top_row + (ShopMenu.board.cursor / 5 - ShopMenu.stock_top_row)) * 5;
        } else {
            ShopMenu.board.cursor++;
        }
    }

    switch (ShopMenu.side) {
        case SHOP_SIDE_STOCK:
            int       se = 2;
            IHAVEITEM saved;
            memcpy(&saved, ShopHaveItemPt, sizeof(IHAVEITEM));

            if (GamePad.Down(PAD_CROSS)) {
                // Put the held item into the stock slot under the cursor.
                if (ShopHaveItemPt->item_no >= ITEM_ATTACH_START && !IsEnableCharge(ShopHaveItemPt->item_no)) {
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                    SetItemShopTalkMode(SHOP_TALK_CANNOT_CHARGE, SHOP_MSG_TALKING);
                    return 0;
                }

                int mode = ShopMenu.board.page;
                int kind = WhatIsKindofItem(ShopHaveItemPt->item_no);

                if (mode != kind && kind != BOARD_PAGE_NONE) {
                    se = 2;
                } else {
                    switch (mode) {
                        case BOARD_PAGE_ITEM:
                            ShopStockPt->SetItemToPos(ShopMenu.board.cursor, &ShopHaveItemPt->item_no, &ShopHaveItemPt->volume);
                            break;
                        case BOARD_PAGE_WEAPON:
                            ShopStockPt->SetWepToPos(ShopMenu.board.cursor, ShopHaveWepPt);

                            if (ShopHaveWepPt->item_no < ITEM_ATTACH_START) {
                                ShopHaveItemPt->item_no = -1;
                                InitHaveWep(ShopHaveWepPt);
                                ShopMenu.board.held_equipped_slot = -1;
                            } else {
                                ShopHaveItemPt->item_no = ShopHaveWepPt->item_no;
                            }

                            break;
                        case BOARD_PAGE_ATTACH:
                            ShopStockPt->SetAttachToPos(ShopMenu.board.cursor, ShopHaveAttachPt);

                            if (ShopHaveAttachPt->item_no < ITEM_ATTACH_START) {
                                ShopHaveItemPt->item_no = -1;
                                InitHaveAttach(ShopHaveAttachPt);
                                ShopMenu.board.held_equipped_slot = -1;
                            } else {
                                ShopHaveItemPt->item_no = ShopHaveAttachPt->item_no;
                            }

                            break;
                    }

                    ShopHaveItemPt->slot_state = SHOP_SLOT_EMPTY;
                }

                if (ShopHaveItemPt->item_no < ITEM_ATTACH_START) {
                    InitAllHaveData();
                } else {
                    ShopHaveItemPt->slot_state = SHOP_SLOT_EMPTY;
                    ShopHaveItemPt->from_page = ShopMenu.board.page;
                    ShopHaveItemPt->from_slot = ShopMenu.board.cursor;
                    se = 1;
                }

                if (memcmp(&saved, ShopHaveItemPt, sizeof(IHAVEITEM)) != 0 || se != 2) {
                    ComMenuSePlay(MENU_SOUND_CONFIRM);
                } else {
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                }
            } else if (GamePad.Down(PAD_TRIANGLE)) {
                // Check whether the good under the cursor can be taken for charging.
                if (ShopHaveItemPt->item_no >= ITEM_ATTACH_START) {
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                    return 0;
                }

                int         ok = 1;
                ATTACH_LIST attach;
                WEAPON_HAVE weapon;
                int         kind;
                int         full;
                s16         item;
                s16         volume;

                switch (ShopMenu.board.page) {
                    case BOARD_PAGE_ITEM:
                        ShopStockPt->GetItemInfo(ShopMenu.board.cursor, &item, &volume);
                        break;
                    case BOARD_PAGE_ATTACH:
                        ShopStockPt->GetAttachInfo(ShopMenu.board.cursor, &attach);
                        item = attach.item_no;
                        break;
                    case BOARD_PAGE_WEAPON:
                        ShopStockPt->GetWeaponInfo(ShopMenu.board.cursor, &weapon);
                        item = weapon.item_no;
                        break;
                }

                GetBoardSpace(item, &kind);
                full = 0;
                int used = 0;
                int max = 0;
                GetNowModeMaxNum(ShopMenu.board.page, &full);

                switch (kind) {
                    case BOARD_PAGE_ITEM: {
                        ITEM_PACK *pack = ShopUserItemPack(ShopUserStatusPt);

                        max = pack->num;

                        for (int i = 0; i < 3; i++) {
                            if (pack->quick_item_slot[i] >= ITEM_DUNGEON_START) {
                                used += pack->quick_item_qty[i];
                            }
                        }

                        for (int i = 0; i < max; i++) {
                            if (pack->item[i] >= ITEM_DUNGEON_START) {
                                used++;
                            }
                        }

                        break;
                    }
                    case BOARD_PAGE_WEAPON: {
                        int i;
                        max = 10;
                        int          chara_no = WhoIsWeaponEquip(item);
                        CUserStatus *status = ShopUserStatusPt;
                        WEAPON_HAVE *weapons = status->chara_weapons[chara_no];

                        for (i = 0; i < 10; i++) {
                            if (weapons[i].item_no >= ITEM_WEAPON_START) {
                                used++;
                            }
                        }

                        break;
                    }
                    case BOARD_PAGE_ATTACH: {
                        int i;
                        max = 40;
                        DNG_CONSUMABLE *attachments = ShopUserStatusPt->consumable_items;

                        for (i = 0; i < 40; i++) {
                            if (attachments[i].id >= ITEM_ATTACH_START) {
                                used++;
                            }
                        }

                        break;
                    }
                }

                if (ShopDataMove.item_no > 0) {
                    used++;
                }

                if (used >= max) {
                    full = 1;
                }

                if (full && item >= ITEM_ATTACH_START) {
                    ok = 0;
                    SetItemShopTalkMode(SHOP_TALK_INVENTORY_OVERFLOW, SHOP_MSG_TALKING);
                }

                if (item < ITEM_ATTACH_START) {
                    ok = 0;
                    SetItemShopTalkMode(SHOP_TALK_NONE, SHOP_MSG_IDLE);
                }

                if (ok) {
                    ShopMenu.talk_mode = SHOP_TALK_CHARGE_TAKE_PROMPT;
                    ComMenuSePlay(MENU_SOUND_CONFIRM);
                } else {
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                }
            } else if (GamePad.Down(PAD_SQUARE)) {
                switch (ShopMenu.board.page) {
                    case BOARD_PAGE_ITEM:
                        ShopStockPt->SeitonItem();
                        break;
                    case BOARD_PAGE_WEAPON:
                        break;
                    case BOARD_PAGE_ATTACH:
                        ShopStockPt->SeitonAttach();
                        break;
                }

                ComMenuSePlay(MENU_SOUND_CONFIRM);
            }

            break;
    }

    return 0;
}

/**
 * Runs the shopkeeper's speech and the model's reaction to it.
 */
void ShopModelMsgFunc(int shop_kind);

} // namespace

namespace {

/**
 * Returns the shop price of one item, which is zero for the item numbers below ITEM_ATTACH_START.
 */
int CalItemMoney(int item_no, int sell) {
    if (item_no < ITEM_ATTACH_START) {
        return 0;
    }

    return GetItemMoney(item_no, sell);
}

/**
 * Totals the shop price of the attachments fitted to a weapon.
 */
int WeaponCalMoney(WEAPON_HAVE *weapon, int sell) {
    int total;
    int i;

    if (weapon == nullptr) {
        return 0;
    }

    total = 0;

    for (i = 0; i < 6; i++) {
        ATTACH_LIST *attach = &weapon->attach[i];

        if (attach != nullptr && attach->item_no >= ITEM_ATTACH_START) {
            total += CalItemMoney(attach->item_no, sell);
        }
    }

    return total;
}

/**
 * Totals the prices of goods currently marked for purchase.
 */
int BuyMoneyCheck2() {
    int        total = 0;
    int        board_max[3] = {100, 60, 40};
    int        i;
    ITEM_PACK *pack = &ShopUserStatusPt->item_pack;

    for (i = 0; i < 100; i++) {
        if (ItemBoardInfo[i] == SHOP_SLOT_SHOP_GOOD) {
            total += CalItemMoney(pack->item[i], 0);
        }
    }

    for (int chara = 0; chara < 6; chara++) {
        for (i = 0; i < 10; i++) {
            if (WeaponBoardInfo[chara][i] == SHOP_SLOT_SHOP_GOOD) {
                WEAPON_HAVE *weapon = &ShopUserStatusPt->chara_weapons[chara][i];
                total += CalItemMoney(weapon->item_no, 0);
                total += WeaponCalMoney(weapon, 0);
            }
        }
    }

    DNG_CONSUMABLE *attach = ShopUserStatusPt->consumable_items;

    for (i = 0; i < 40; i++, attach++) {
        if (AttachBoardInfo[i] == SHOP_SLOT_SHOP_GOOD) {
            total += CalItemMoney(attach->id, 0);
        }
    }

    return total;
}

/**
 * Totals what the goods currently marked for sale fetch.
 */
int SellMoneyCheck2() {
    int total = 0;
    int i;

    for (i = 0; i < 30; i++) {
        if (ShopBoardInfo[i] == SHOP_SLOT_PLAYER_ITEM) {
            int item_no = ShopListPt[i].item_no;

            if (item_no >= ITEM_ATTACH_START) {
                int money = CalItemMoney(item_no, 1);

                if (item::KindOf(item_no) == item::Kind::Weapon) {
                    money += WeaponCalMoney(&ShopListPt[i].data.weapon, 1);
                }

                total += money;
            }
        }
    }

    return total;
}

/**
 * Settles which goods are marked for purchase against what may be afforded.
 */
void IncludeBuyItem2() {
    int          buy = BuyMoneyCheck2();
    int          balance = SellMoneyCheck2() - buy;
    CUserStatus *status;
    int          money;
    int          i;
    int          j;

    for (i = 0; i < 30; i++) {
        if (ShopBoardInfo[i] == SHOP_SLOT_PLAYER_ITEM) {
            ShopBoardInfo[i] = SHOP_SLOT_EMPTY;
            memset(&ShopListPt[i], 0, sizeof(SHOP_ITEMLIST));
        }
    }

    for (j = 0; j < 100; j++) {
        if (ItemBoardInfo[j] == SHOP_SLOT_SHOP_GOOD) {
            ItemBoardInfo[j] = SHOP_SLOT_PLAYER_ITEM;
        }
    }

    // All six characters' weapon rows, walked as one run of sixty slots.
    for (i = 0; i < 60; i++) {
        if (WeaponBoardInfo[0][i] == SHOP_SLOT_SHOP_GOOD) {
            WeaponBoardInfo[0][i] = SHOP_SLOT_PLAYER_ITEM;
        }
    }

    for (i = 0; i < 40; i++) {
        if (AttachBoardInfo[i] == SHOP_SLOT_SHOP_GOOD) {
            AttachBoardInfo[i] = SHOP_SLOT_PLAYER_ITEM;
        }
    }

    status = ShopUserStatusPt;
    money = status->money + balance;

    if (money >= 0xFFFF) {
        status->money = 0xFFFF;
    } else {
        status->money = money;
    }

    ItemShopGoodInitialize(ShopMenu.shop_no);
    ItemPosInfoInit();
}

/**
 * Reports the bit flags that prevent the marked item purchase.
 */
int CheckBuyItemFunc2() {
    int flags = 1;
    int shop_slot;

    for (shop_slot = 0; shop_slot < 30; shop_slot++) {
        if (ShopBoardInfo[shop_slot] == SHOP_SLOT_PLAYER_ITEM) {
            flags |= 2;
            break;
        }
    }

    int        carried = 0;
    ITEM_PACK *pack = ShopUserItemPack(ShopUserStatusPt);
    int        i;

    for (i = 0; i < 3; i++) {
        if (pack->quick_item_slot[i] >= ITEM_DUNGEON_START) {
            carried += pack->quick_item_qty[i];
        }
    }

    for (i = 0; i < pack->num; i++) {
        if (pack->item[i] >= ITEM_DUNGEON_START) {
            carried++;
        }
    }

    int  board_max[3] = {100, 60, 40};
    s32 *board_info[3] = {ItemBoardInfo, WeaponBoardInfo[0], AttachBoardInfo};
    int  board;
    int  slot;

    for (board = 0; board < 3; board++) {
        for (slot = 0; slot < board_max[board]; slot++) {
            if (board_info[board][slot] == SHOP_SLOT_SHOP_GOOD) {
                flags |= 4;
                break;
            }
        }

        if (flags & 4) {
            break;
        }
    }

    if ((flags & 4) && carried > pack->num) {
        flags = 8;
    }

    return flags;
}

/**
 * Leaves the item shop, returning the goods not bought and recording the shop game flag.
 */
void ExitItemShop2() {
    CDngStatusData *dng_status;

    ShopCancelGoodReturn2();
    ShopMenuExit();

    if (SaveData != nullptr && ShopMenu.shop_no == 1 && !SaveData->GetGameFlag(0xC8)) {
        dng_status = SaveData->GetDngStatus();

        if (dng_status != nullptr && dng_status->SearchItemIndexNo(5) >= 0) {
            SaveData->SetGameFlag(0xC8, 1);
        }
    }
}

/**
 * Drops the shop special good from the stock once the player already carries one.
 */
void ShopSpecialFunc() {
    int          found;
    int          i;
    WEAPON_HAVE *weapons;

    if (ShopMenu.shop_no == 1) {
        found = 0;
        weapons = ShopUserStatusPt->chara_weapons[0];

        for (i = 0; i < 10; i++) {
            if (weapons[i].item_no == 5) {
                found = 1;
                break;
            }
        }

        if (ShopDataMove.item_no == 5) {
            found = 1;
        }

        if (found) {
            for (i = 0; i < 30; i++) {
                if (ShopListPt[i].item_no == 5 && ShopBoardInfo[i] == SHOP_SLOT_SHOP_GOOD) {
                    memset(&ShopListPt[i], 0, sizeof(SHOP_ITEMLIST));
                    ShopBoardInfo[i] = SHOP_SLOT_EMPTY;
                    return;
                }
            }
        }
    }
}

} // namespace

s32 sort_table[9] = {9, 0, 1, 2, 3, 4, 5, 6, 7};
// A sixth for ATTACHKIND_OTHER, which retail read past the table's end (a number of no kind, like the blank 110).
s32 asort_table[6] = {5, 1, 2, 3, 4, 5};
s32 sort_top_type = ITEM_SORT_FOOD;
s32 asort_top_type = 1;

int CompItem1(int first_item_no, int second_item_no) {
    ITEM_DATA *first = GetItemData(first_item_no);
    ITEM_DATA *second = GetItemData(second_item_no);
    int        first_priority = 0;
    int        second_priority = 0;

    if (first != nullptr) {
        first_priority = sort_table[first->sort_key];
    }

    if (second != nullptr) {
        second_priority = sort_table[second->sort_key];
    }

    if (first_item_no < ITEM_DUNGEON_START) {
        first_priority = 9;
    }

    if (second_item_no < ITEM_DUNGEON_START) {
        second_priority = 9;
    }

    if (second_priority < first_priority) {
        return 1;
    }

    if (first_priority < second_priority) {
        return -1;
    }

    if (second_item_no < first_item_no) {
        return 1;
    }

    if (first_item_no < second_item_no) {
        return -1;
    }

    return 0;
}

int SeitonShopItemBoardSub(ITEM_PACK *pack) {
    int sort_type = sort_top_type;
    int first_slot;
    int second_slot;
    int moved;

    for (first_slot = 0; first_slot < ITEM_SORT_COUNT; first_slot++) {
        sort_table[sort_type] = first_slot;
        sort_type++;

        if (sort_type >= ITEM_SORT_COUNT) {
            sort_type = ITEM_SORT_NONE;
        }
    }

    sort_table[ITEM_SORT_NONE] = 9;
    moved = false;

    for (first_slot = 0; first_slot < pack->num - 1; first_slot++) {
        for (second_slot = first_slot + 1; second_slot < pack->num; second_slot++) {
            if (CompItem1(pack->item[first_slot], pack->item[second_slot]) > 0) {
                SwapItem(pack, first_slot, second_slot);
                MenuDataSwap(&ItemBoardInfo[first_slot], &ItemBoardInfo[second_slot]);
                moved = true;
            }
        }
    }

    return moved;
}

namespace {

/**
 * Sorts the item board, trying each ordering until one changes it.
 */
void SeitonShopItemBoard(ITEM_PACK *pack) {
    int i;

    if (pack == nullptr) {
        return;
    }

    for (i = 0; i < ITEM_SORT_COUNT; i++) {
        if (SeitonShopItemBoardSub(pack)) {
            return;
        }

        sort_top_type++;

        if (sort_top_type >= ITEM_SORT_COUNT) {
            sort_top_type = ITEM_SORT_FOOD;
        }
    }
}

} // namespace

int CompAttach1(ATTACH_LIST *first, ATTACH_LIST *second) {
    int first_priority = asort_table[GetAttachKind(first->item_no)];
    int second_priority = asort_table[GetAttachKind(second->item_no)];
    int second_item_no;
    int first_item_no;

    first_item_no = first->item_no;

    if (ITEM_ATTACH_START > first_item_no) {
        first_priority = 5;
    }

    second_item_no = second->item_no;

    if (ITEM_ATTACH_START > second_item_no) {
        second_priority = 5;
    }

    if (second_priority < first_priority) {
        return 1;
    }

    if (first_priority < second_priority) {
        return -1;
    }

    if (first_item_no > second_item_no) {
        return 1;
    }

    if (first_item_no < second_item_no) {
        return -1;
    }

    return 0;
}

int SeitonShopAttachBoardSub(ATTACH_LIST *attachments) {
    int sort_type = asort_top_type;
    int first_slot;
    int second_slot;
    int moved;

    for (first_slot = 0; first_slot < 5; first_slot++) {
        asort_table[sort_type] = first_slot;
        sort_type++;

        if (sort_type >= 5) {
            sort_type = 0;
        }
    }

    asort_table[0] = 5;
    moved = false;

    for (first_slot = 0; first_slot < 39; first_slot++) {
        for (second_slot = first_slot + 1; second_slot < 40; second_slot++) {
            if (CompAttach1(&attachments[first_slot], &attachments[second_slot]) > 0) {
                MenuDataSwap(&attachments[first_slot], &attachments[second_slot]);
                MenuDataSwap(&AttachBoardInfo[first_slot], &AttachBoardInfo[second_slot]);
                moved = true;
            }
        }
    }

    return moved;
}

namespace {

/**
 * Sorts the attachment board, trying each ordering until one changes it.
 */
int SeitonShopAttachBoard(ATTACH_LIST *list) {
    int i;

    if (list == nullptr) {
        return 0;
    }

    for (i = 0; i < 5; i++) {
        if (SeitonShopAttachBoardSub(list)) {
            break;
        }

        asort_top_type++;

        if (asort_top_type >= 5) {
            asort_top_type = 0;
        }
    }

    return 1;
}

} // namespace

int ItemShopLoop2() {
    int done;

    ReadBG();
    done = ItemShopKey2();
    ItemShopDraw2();

    if (done) {
        ExitItemShop2();
    }

    return done;
}

int CheckSideKey2() {
    int se;

    if (GamePad.Down(PAD_UP | PAD_LEFT) != 0) {
        ShopMenu.side = SHOP_SIDE_STOCK;
        ShopMenu.board.cursor_area = PERSONAL_BOARD_AREA_CELLS;
        ShopMenu.board.cursor = (ShopMenu.stock_top_row + 3) * 5 + 3;
    }

    if (GamePad.Down(PAD_CROSS) != 0) {
        ShopMenu.key_used = 1;

        if (ShopHaveItemPt->item_no >= ITEM_ATTACH_START) {
            se = 2;
        } else {
            int flags = CheckBuyItemFunc2();

            if (flags & 1) {
                se = 2;
                SetItemShopTalkMode(SHOP_TALK_NOTHING_MARKED, SHOP_MSG_TALKING);
            }

            if ((flags & 2) || (flags & 4)) {
                int balance;
                int buy;
                int money = ShopUserStatusPt->money;
                buy = BuyMoneyCheck2();
                int sell = SellMoneyCheck2();
                balance = money + (sell - buy);

                if (balance < 0) {
                    SetItemShopTalkMode(SHOP_TALK_NOT_ENOUGH_MONEY, SHOP_MSG_TALKING);
                    se = 2;
                } else if (balance > 0xFFFF) {
                    SetItemShopTalkMode(SHOP_TALK_TOO_MUCH_MONEY, SHOP_MSG_TALKING);
                    se = 2;
                } else {
                    SetItemShopTalkMode(SHOP_TALK_CONFIRM_DEAL, SHOP_MSG_TALKING);
                    se = 1;
                }
            }

            if (flags & 8) {
                SetItemShopTalkMode(SHOP_TALK_INVENTORY_OVERFLOW, SHOP_MSG_TALKING);
            }
        }

        ComMenuSePlay(se);
    }

    if (GamePad.Down(PAD_RIGHT) != 0) {
        ShopMenu.side = SHOP_SIDE_PERSONAL;
        ShopMenu.board.cursor = (ShopMenu.board.top_row + 3) * 5;
    }

    return 0;
}

namespace {

/**
 * Puts every marked good back where it came from.
 */
void ShopCancelGoodReturn2() {
    int          count = -1;
    int          page = BOARD_PAGE_NONE;
    s32         *info;
    auto        *attach = reinterpret_cast<ATTACH_LIST *>(ShopUserStatusPt->consumable_items);
    ITEM_PACK   *pack = ShopUserItemPack(ShopUserStatusPt);
    WEAPON_HAVE *weapon;
    int          space;
    int          chara_no;
    int          slot_no;

    // Gather every marked item, weapon and attachment into the work buffer.
    for (int i = 0; i < 100; i++) {
        if (ItemBoardInfo[i] == SHOP_SLOT_SHOP_GOOD) {
            count++;
            ShopWorkBuf[count].item_no = pack->item[i];
            ShopWorkBuf[count].data.volume = pack->item_vol[i];
            pack->item[i] = 0;
            pack->item_vol[i] = 0;
            ItemBoardInfo[i] = SHOP_SLOT_EMPTY;
        }
    }

    for (int i = 0; i < 60; i++) {
        if (WeaponBoardInfo[0][i] == SHOP_SLOT_SHOP_GOOD) {
            chara_no = i / 10;
            slot_no = i % 10;
            CUserStatus *status = ShopUserStatusPt;
            WEAPON_HAVE *row = status->chara_weapons[chara_no];
            weapon = &row[slot_no];

            if (weapon->item_no >= ITEM_WEAPON_START) {
                count++;
                ShopWorkBuf[count].item_no = weapon->item_no;
                memcpy(&ShopWorkBuf[count].data, weapon, sizeof(WEAPON_HAVE));
                InitHaveWep(weapon);
                WeaponBoardInfo[0][i] = SHOP_SLOT_EMPTY;
            }
        }
    }

    for (int i = 0; i < 40; i++) {
        if (AttachBoardInfo[i] == SHOP_SLOT_SHOP_GOOD && attach != nullptr) {
            count++;
            ATTACH_LIST *list = &attach[i];
            ShopWorkBuf[count].item_no = list->item_no;
            memcpy(&ShopWorkBuf[count].data, list, sizeof(ATTACH_LIST));
            InitHaveAttach(list);
            AttachBoardInfo[i] = SHOP_SLOT_EMPTY;
        }
    }

    // Put the goods on the shop board back on the board they came from.
    for (int i = 0; i < 30; i++) {
        if (ShopBoardInfo[i] == SHOP_SLOT_PLAYER_ITEM) {
            int item_no = ShopListPt[i].item_no;

            if (item_no >= ITEM_ATTACH_START) {
                space = GetBoardSpace(item_no, &page);

                if (space >= 0) {
                    switch (page) {
                        case BOARD_PAGE_ITEM:
                            pack->item[space] = item_no;
                            pack->item_vol[space] = ShopListPt[i].data.param[0];
                            info = ItemBoardInfo;
                            break;
                        case BOARD_PAGE_WEAPON: {
                            chara_no = space / 10;
                            slot_no = space % 10;
                            WEAPON_HAVE *row = ShopUserStatusPt->chara_weapons[chara_no];
                            weapon = &row[slot_no];
                            memcpy(weapon, &ShopListPt[i].data, sizeof(WEAPON_HAVE));
                            weapon->item_no = item_no;
                            info = WeaponBoardInfo[0];
                            break;
                        }
                        case BOARD_PAGE_ATTACH: {
                            ATTACH_LIST *list = &attach[space];
                            memcpy(list, &ShopListPt[i].data, sizeof(ATTACH_LIST));
                            list->item_no = item_no;
                            info = AttachBoardInfo;
                            break;
                        }
                    }

                    info[space] = SHOP_SLOT_PLAYER_ITEM;
                    memset(&ShopListPt[i], 0, sizeof(SHOP_ITEMLIST));
                    ShopBoardInfo[i] = SHOP_SLOT_EMPTY;
                }
            }
        }
    }

    // Refill the emptied shop slots from the work buffer.
    int next = 0;

    for (int i = 0; i < 30; i++) {
        if (ShopListPt[i].item_no < ITEM_ATTACH_START) {
            if (next > count) {
                break;
            }

            ShopBoardInfo[i] = SHOP_SLOT_SHOP_GOOD;
            memcpy(&ShopListPt[i], &ShopWorkBuf[next], sizeof(SHOP_ITEMLIST));
            ShopListPt[i].item_no = ShopWorkBuf[next].item_no;
            next++;
        }
    }
}

/**
 * Chooses the line the shopkeeper says for the shop's current state.
 */
int GetNowMasterMsgNo2(int shop_kind, int shop_no) {
    int mes_no;
    int base = shop_kind * 2000;

    mes_no = base + 2000 + shop_no * 100;

    switch (ShopMenu.talk_mode) {
        case SHOP_TALK_GREETING:
            break;
        case SHOP_TALK_CANNOT_CHARGE:
            mes_no += 0x32;
            break;
        case SHOP_TALK_NOT_ENOUGH_MONEY:
            mes_no += 0x34;
            break;
        case SHOP_TALK_TOO_MUCH_MONEY:
            mes_no += 0x38;
            break;
        case SHOP_TALK_NOTHING_MARKED:
            mes_no += 0x33;
            break;
        case SHOP_TALK_CANNOT_SELL:
            mes_no += 0x36;
            break;
        case SHOP_TALK_WEAPON_EQUIPPED:
            mes_no += 0x35;
            break;
        case SHOP_TALK_STOCK_FULL:
            mes_no += 0x3A;
            break;
        case SHOP_TALK_NO_SPACE:
        case SHOP_TALK_INVENTORY_OVERFLOW:
            mes_no += 0x37;
            break;
        case SHOP_TALK_DEAL_PENDING:
            mes_no += 0x41;
            break;
        case SHOP_TALK_CONFIRM_DEAL: {
            int flags = CheckBuyItemFunc2();

            if (flags & 2) {
                mes_no = base + 2070 + shop_no * 100;
            }

            if (flags & 4) {
                mes_no = base + 2071 + shop_no * 100;
            }

            if (flags & 6) {
                mes_no = base + 2072 + shop_no * 100;
            }

            break;
        }
        case SHOP_TALK_DEAL_DONE:
            mes_no += 0x4B;
            break;
        case SHOP_TALK_LEAVE_PROMPT:
            mes_no += 0x5A;
            break;
        case SHOP_TALK_GOODBYE:
        case SHOP_TALK_FADE_OUT:
            mes_no += 0x5B;
            break;
        case SHOP_TALK_NONE:
            switch (ShopMenu.side) {
                case SHOP_SIDE_STOCK:
                    mes_no += 0x14;
                    break;
                case SHOP_SIDE_PERSONAL:
                    if (ShopMenu.board.cursor_area == PERSONAL_BOARD_AREA_TRASH) {
                        mes_no += 0x28;
                    } else {
                        mes_no += 0x1E;
                    }

                    break;
                case SHOP_SIDE_CHECK_BUTTON:
                    mes_no += 0x3C;
                    break;
            }

            break;
    }

    return mes_no;
}

/**
 * Runs the shopkeeper's speech and the model's reaction to it.
 */
void ShopModelMsgFunc(int shop_kind) {
    if (ShopMenu.person_state == 2) {
        int motion = ShopMenu.motion;

        switch (ShopMenu.msg_mode) {
            case SHOP_MSG_IDLE:
                motion = 0;

                if (GamePad.AllOn()) {
                    ShopMenu.idle_count = 0;
                } else {
                    ShopMenu.idle_count++;

                    if (ShopMenu.idle_count >= 0x140) {
                        ShopMenu.msg_mode = SHOP_MSG_TALKING;
                        motion = 3;
                    }
                }

                break;
            case SHOP_MSG_TALKING:
                switch (ShopMenu.talk_mode) {
                    case SHOP_TALK_NONE:
                        if (GamePad.AllOn()) {
                            ShopMenu.msg_mode = SHOP_MSG_IDLE;
                            ShopMenu.idle_count = 0;
                            motion = 0;
                        }

                        break;
                    default:
                        motion = 3;
                        break;
                }

                break;
        }

        if (ShopMenu.msg_mode == SHOP_MSG_TALKING) {
            int msg_no = GetNowMasterMsgNo2(shop_kind, ShopMenu.shop_no);

            if (ShopMenu.msg_no != msg_no || GamePad.Down(PAD_CIRCLE | PAD_CROSS)) {
                ShopMenu.msg_no = msg_no;
                CommonMenuMes3.mes_made = -1;
                CommonMenuMes3.MakeMesWin(ShopMenu.msg_no);
                motion = 3;
            }

            switch (ShopMenu.talk_mode) {
                case SHOP_TALK_FADE_OUT:
                case SHOP_TALK_FADE_IN:
                    break;
                default:
                    if (ShopMenu.person_state) {
                        SetShopTalkMsgPos();
                        CommonMenuMes3.tail_on = true;
                        CommonMenuMes3.auto_pos = MES_POS_BOTTOM;
                        CommonMenuMes3.Step();

                        if (ShopMenu.draw_delay >= 4) {
                            CommonMenuMes3.DrawMesWin();
                        }

                        setbilinear(0);
                    }

                    break;
            }
        }

        switch (CommonMenuMes3.State()) {
            case CLSMES_CLOSED:
            case CLSMES_FADE_OUT:
                motion = 0;
                break;
            case CLSMES_FADE_IN:
            case CLSMES_REVEALING:
                motion = 3;
                break;
        }

        if (ShopMenu.motion != motion) {
            ShopMenu.motion = motion;
            MenuCharaFrame.SetMotion(ShopMenu.motion, 0);
        }
    }
}

/**
 * Places the shopkeeper's speech bubble above their model.
 */
void SetShopTalkMsgPos() {
    float pos[4];
    int   screen[6];
    int   msg_pos[2];
    float scale[3];

    sceVu0CopyVector(pos, MenuCharaFrame.pos);
    MenuCharaFrame.GetScale(scale);
    pos[0] -= 2.0f;
    pos[1] += 0.85f * MenuCharaFrame.body_height;
    pos[3] = 1.0f;
    MGRotTransPers2D(screen, pos, 0);
    msg_pos[0] = screen[0];
    msg_pos[1] = screen[1];
    CommonMenuMes3.AutoSet(msg_pos);
}

} // namespace

void ItemShopGetPacFileName(int shop_kind, int shop_no, char *file_name) {
    PortItemShopGetPacFileName(shop_kind, shop_no, file_name);
}

void ItemShopGetImgFileName(int shop_kind, int shop_no, char *file_name) {
    PortItemShopGetImgFileName(shop_kind, shop_no, file_name);
}

void ItemShopMemoryAlloc() {
    ShopBoardInfo = reinterpret_cast<s32 *>(ShopCashBuffer.Alloc(0x78));
    ItemBoardInfo = reinterpret_cast<s32 *>(ShopCashBuffer.Alloc(0x190));
    WeaponBoardInfo = reinterpret_cast<s32(*)[10]>(ShopCashBuffer.Alloc(0xF0));
    AttachBoardInfo = reinterpret_cast<s32 *>(ShopCashBuffer.Alloc(0xA0));
    memset(ShopBoardInfo, 0, 0x78);
    memset(ItemBoardInfo, 0, 0x190);
    memset(WeaponBoardInfo, 0, 0xF0);
    memset(AttachBoardInfo, 0, 0xA0);
    ShopListPt = reinterpret_cast<SHOP_ITEMLIST *>(ShopCashBuffer.Alloc(0x1D88));
    memset(ShopListPt, 0, 0x1D88);
    ShopWorkBuf = reinterpret_cast<SHOP_ITEMLIST *>(ShopCashBuffer.Alloc(0x1D88));
}

void ItemPosInfoInit() {
    int        i;
    int        j;
    ITEM_PACK *pack = ShopUserItemPack(ShopUserStatusPt);

    for (i = 0; i < 100; i++) {
        if (pack->item[i] >= ITEM_DUNGEON_START) {
            ItemBoardInfo[i] = SHOP_SLOT_PLAYER_ITEM;

            if (DebugMode) {
                std::println("{},  item exist is {}", i, pack->item[i]);
            }
        } else {
            ItemBoardInfo[i] = SHOP_SLOT_EMPTY;
        }
    }

    for (i = 0; i < 6; i++) {
        CUserStatus *status = ShopUserStatusPt;
        WEAPON_HAVE *weapons = status->chara_weapons[i];

        for (j = 0; j < 10; j++) {
            s16 item_no = weapons[j].item_no;

            if (item_no >= ITEM_WEAPON_START) {
                WeaponBoardInfo[i][j] = SHOP_SLOT_PLAYER_ITEM;

                if (DebugMode) {
                    std::println("{},  wep exist is {}", i * 10 + j, item_no);
                }
            } else {
                WeaponBoardInfo[i][j] = SHOP_SLOT_EMPTY;
            }
        }
    }

    DNG_CONSUMABLE *attach = ShopUserStatusPt->consumable_items;

    for (i = 0; i < 40; i++) {
        if (attach[i].id >= ITEM_ATTACH_START) {
            AttachBoardInfo[i] = SHOP_SLOT_PLAYER_ITEM;

            if (DebugMode) {
                std::println("{},  attach exist is {}", i, attach[i].id);
            }
        } else {
            AttachBoardInfo[i] = SHOP_SLOT_EMPTY;
        }
    }
}

namespace {

/**
 * Fills the goods board from one shop's list.
 */
void ItemShopGoodInitialize(int shop_no) {
    s16 *list = GetItemShopList(shop_no);

    for (int i = 0; i < 20; i++) {
        s16 item_no = list[i];

        if (item_no >= ITEM_ATTACH_START) {
            switch (WhatIsKindofItem(item_no)) {
                case BOARD_PAGE_WEAPON:
                    WepDataListToHaveCopy(item_no, &ShopListPt[i].data.weapon);
                    break;
                case BOARD_PAGE_ATTACH:
                    AttachDataListToHaveCopy(item_no, &ShopListPt[i].data.attach);

                    if (item::AttachmentRoll(item_no) >= 0) {
                        ShopListPt[i].data.param[item::AttachmentRoll(item_no) + 4] = 1;
                    }

                    break;
                case BOARD_PAGE_ITEM:
                    ShopListPt[i].data.volume = ItemDataToHaveCopy(item_no);
                    break;
                default:
                    memset(&ShopListPt[i], 0, sizeof(SHOP_ITEMLIST));
                    break;
            }

            ShopListPt[i].item_no = item_no;
            ShopBoardInfo[i] = SHOP_SLOT_SHOP_GOOD;
        } else {
            memset(&ShopListPt[i], 0, sizeof(SHOP_ITEMLIST));
            ShopBoardInfo[i] = SHOP_SLOT_EMPTY;
        }
    }

    for (int i = 20; i < 30; i++) {
        ShopBoardInfo[i] = SHOP_SLOT_EMPTY;
        memset(&ShopListPt[i], 0, sizeof(SHOP_ITEMLIST));
    }

    ShopSpecialFunc();
    InitAllHaveData();
}

} // namespace

void InitItemShop2(int *tex_block, int shop_no, int mode) {
    ShopMenuInit(tex_block, shop_no, mode);
    ItemShopMemoryAlloc();
    ItemShopGoodInitialize(shop_no);
    ItemPosInfoInit();
    InitAllHaveData();
    ShopHaveItemPt->slot_state = SHOP_SLOT_EMPTY;
    ShopMenu.board.cursor = 0;
    ShopMenu.side = SHOP_SIDE_STOCK;
    ShopMenu.stock_top_row = 0;
    ShopMenu.stock_scroll = 142.0f + 114.0f * ShopMenu.stock_top_row / 6.0f;
    ShopMenu.stock_y = 0x7E - ShopMenu.stock_top_row * 0x28;
    ShopMenu.cursor_x = 86.0f;
    ShopMenu.cursor_y = 152.0f;
    ShopMenu.cursor_x = (ShopMenu.board.cursor % 5) * 0x28 + 0x154;
    ShopMenu.cursor_y = 120.0f;
    GetMainMenuRightHelpWinLangOffset(ShopHelpWinPos[0], ShopHelpWinPos[1], ShopHelpWinW, ShopHelpWinH);
}

namespace {

/**
 * Moves the cursor across the item shop's board and swaps or buys the good under it.
 */
void ItemShopSelectKey2() {
    int           i;
    MENU_ITEMDATA swap_data[2];
    int           swap_item[2];

    if (GamePad.Down(PAD_UP) != 0) {
        ShopMenu.board.cursor -= 5;

        if (ShopMenu.board.cursor < 0) {
            ShopMenu.board.cursor += 5;
        }

        if (ShopMenu.board.cursor / 5 < ShopMenu.stock_top_row) {
            ShopMenu.stock_top_row--;
        }
    }

    if (GamePad.Down(PAD_DOWN) != 0) {
        if (ShopMenu.board.cursor >= 25) {
            ShopMenu.side = SHOP_SIDE_CHECK_BUTTON;
        } else {
            ShopMenu.board.cursor += 5;
        }

        if (ShopMenu.stock_top_row + 3 < ShopMenu.board.cursor / 5) {
            ShopMenu.stock_top_row++;
        }
    }

    if (GamePad.Down(PAD_LEFT) != 0 && ShopMenu.board.cursor % 5 != 0) {
        ShopMenu.board.cursor--;
    }

    if (GamePad.Down(PAD_RIGHT) != 0) {
        if (ShopMenu.board.cursor % 5 == 4) {
            ShopMenu.side = SHOP_SIDE_PERSONAL;
            ShopMenu.board.cursor = (ShopMenu.board.top_row + (ShopMenu.board.cursor / 5 - ShopMenu.stock_top_row)) * 5;
        } else {
            ShopMenu.board.cursor++;
        }
    }

    if (ShopMenu.side == SHOP_SIDE_STOCK && ShopMenu.board.cursor > 30) {
        while (ShopMenu.board.cursor > 30) {
            ShopMenu.board.cursor -= 5;
        }

        ShopMenu.stock_top_row = ShopMenu.board.cursor / 5 - 2;
        ShopMenu.side = SHOP_SIDE_CHECK_BUTTON;
        return;
    }

    if (GamePad.Down(PAD_CROSS) != 0) {
        ShopMenu.key_used = 1;
        int cursor = ShopMenu.board.cursor;
        int shop_info = ShopBoardInfo[cursor];

        if (ShopListPt[cursor].item_no < ITEM_ATTACH_START && ShopHaveItemPt->item_no < ITEM_ATTACH_START) {
            ComMenuSePlay(MENU_SOUND_REFUSE);
            return;
        }

        int enable = IsEnableCharge(ShopHaveItemPt->item_no);

        if (enable != 0) {
            int item_no = ShopHaveItemPt->item_no;

            if (item_no >= ITEM_DUNGEON_START) {
                ITEM_DATA *data = GetItemData(item_no);

                if (data != nullptr) {
                    if (data->kind_flags & ITEMKINDF_THROWABLE) {
                        enable = false;
                    }

                    if (ShopHaveItemPt->item_no == ITEM_FISHING_ROD) {
                        enable = false;
                    }
                }
            }

            if (WeaponSealed(ShopHaveItemPt->item_no)) {
                enable = false;
            }
        }

        if (ShopMenu.board.held_equipped_slot >= 0) {
            ComMenuSePlay(MENU_SOUND_REFUSE);
            SetItemShopTalkMode(SHOP_TALK_WEAPON_EQUIPPED, SHOP_MSG_TALKING);
            return;
        }

        if (enable == 0) {
            ComMenuSePlay(MENU_SOUND_REFUSE);
            SetItemShopTalkMode(SHOP_TALK_CANNOT_SELL, SHOP_MSG_TALKING);
            return;
        }

        shop_info = ShopBoardInfo[cursor];
        int have_info = ShopHaveItemPt->slot_state;
        memset(swap_data, 0, sizeof(swap_data));
        SHOP_ITEMLIST *good = &ShopListPt[cursor];
        int            held_kind;
        int            good_kind = WhatIsKindofItem(good->item_no);
        swap_item[0] = good->item_no;

        switch (good_kind) {
            case BOARD_PAGE_ITEM:
                swap_data[0].volume = good->data.volume;
                break;
            case BOARD_PAGE_WEAPON:
                memcpy(&swap_data[0], &good->data, sizeof(WEAPON_HAVE));
                break;
            case BOARD_PAGE_ATTACH:
                memcpy(&swap_data[0], &good->data, sizeof(ATTACH_LIST));
                break;
            default:
                InitShopItemListData(good);
                break;
        }

        held_kind = WhatIsKindofItem(ShopHaveItemPt->item_no);
        swap_item[1] = ShopHaveItemPt->item_no;

        switch (held_kind) {
            case BOARD_PAGE_ITEM:
                swap_data[1].volume = ShopHaveItemPt->volume;
                break;
            case BOARD_PAGE_WEAPON:
                memcpy(&swap_data[1], ShopHaveWepPt, sizeof(WEAPON_HAVE));
                break;
            case BOARD_PAGE_ATTACH:
                memcpy(&swap_data[1], ShopHaveAttachPt, sizeof(ATTACH_LIST));
                break;
        }

        switch (good_kind) {
            case BOARD_PAGE_ITEM:
                ShopHaveItemPt->volume = swap_data[0].volume;
                break;
            case BOARD_PAGE_WEAPON:
                memcpy(ShopHaveWepPt, &swap_data[0], sizeof(WEAPON_HAVE));
                break;
            case BOARD_PAGE_ATTACH:
                memcpy(ShopHaveAttachPt, &swap_data[0], sizeof(ATTACH_LIST));
                break;
        }

        ShopHaveItemPt->item_no = swap_item[0];

        switch (held_kind) {
            case BOARD_PAGE_ITEM:
                good->data.volume = swap_data[1].volume;
                break;
            case BOARD_PAGE_WEAPON:
                memcpy(&good->data, &swap_data[1], sizeof(WEAPON_HAVE));
                break;
            case BOARD_PAGE_ATTACH:
                memcpy(&good->data, &swap_data[1], sizeof(ATTACH_LIST));
                break;
        }

        good->item_no = swap_item[1];
        ShopHaveItemPt->slot_state = shop_info;
        ShopBoardInfo[cursor] = have_info;

        if (ShopHaveItemPt->item_no < ITEM_ATTACH_START) {
            InitAllHaveData();
            ShopMenu.board.held_equipped_slot = -1;
        } else {
            ShopHaveItemPt->last_slot = cursor;
            ShopMenu.board.page = good_kind;
            PersonalBoardLimmitCheck();
        }

        ComMenuSePlay(MENU_SOUND_CONFIRM);
    } else if (GamePad.Down(PAD_TRIANGLE) != 0) {
        ShopMenu.key_used = 1;

        if (ShopHaveItemPt->item_no >= ITEM_ATTACH_START) {
            ComMenuSePlay(MENU_SOUND_REFUSE);
            return;
        }

        if (ShopBoardInfo[ShopMenu.board.cursor] == SHOP_SLOT_SHOP_GOOD) {
            int money = ShopUserStatusPt->money;
            int item_no = ShopListPt[ShopMenu.board.cursor].item_no;
            int price = CalItemMoney(item_no, 0);
            int enable = true;

            if (item_no < ITEM_ATTACH_START) {
                enable = false;
            }

            if (money < price) {
                enable = false;
                SetItemShopTalkMode(SHOP_TALK_NOT_ENOUGH_MONEY, SHOP_MSG_TALKING);
            }

            int page = WhatIsKindofItem(item_no);

            if (GetBoardSpace(item_no, &page) < 0) {
                enable = false;
                SetItemShopTalkMode(SHOP_TALK_NO_SPACE, SHOP_MSG_TALKING);
            }

            int full = 0;
            int max = 0;
            int used = 0;
            int owner = WhoIsWeaponEquip(item_no);

            switch (page) {
                case BOARD_PAGE_ITEM: {
                    int        j;
                    ITEM_PACK *pack = &ShopUserStatusPt->item_pack;
                    max = pack->num;

                    for (j = 0; j < 3; j++) {
                        if (pack->quick_item_slot[j] >= ITEM_DUNGEON_START) {
                            used += pack->quick_item_qty[j];
                        }
                    }

                    for (int k = 0; k < max; k++) {
                        if (pack->item[k] >= ITEM_DUNGEON_START) {
                            used++;
                        }
                    }

                    break;
                }
                case BOARD_PAGE_WEAPON: {
                    int j;
                    max = 10;
                    CUserStatus *status = ShopUserStatusPt;
                    WEAPON_HAVE *weapons = status->chara_weapons[owner];

                    for (j = 0; j < 10; j++) {
                        if (weapons[j].item_no >= ITEM_WEAPON_START) {
                            used++;
                        }
                    }

                    break;
                }
                case BOARD_PAGE_ATTACH: {
                    int j;
                    max = 40;
                    DNG_CONSUMABLE *attach = ShopUserStatusPt->consumable_items;

                    for (j = 0; j < 40; j++) {
                        if (attach[j].id >= ITEM_ATTACH_START) {
                            used++;
                        }
                    }

                    break;
                }
            }

            if (ShopDataMove.item_no > 0) {
                used++;
            }

            for (int k = 0; k < 30; k++) {
                if (page >= 0 && page == WhatIsKindofItem(ShopListPt[k].item_no) && ShopBoardInfo[k] == SHOP_SLOT_PLAYER_ITEM) {
                    if (page == BOARD_PAGE_WEAPON) {
                        if (owner == WhoIsWeaponEquip(ShopListPt[k].item_no)) {
                            used++;
                        }
                    } else {
                        used++;
                    }
                }
            }

            if (used >= max) {
                full = 1;
            }

            if (full != 0) {
                enable = false;
                SetItemShopTalkMode(SHOP_TALK_NO_SPACE, SHOP_MSG_TALKING);
            }

            if (enable != 0) {
                ShopMenu.talk_mode = SHOP_TALK_BUY_PROMPT;
                ComMenuSePlay(MENU_SOUND_CONFIRM);
            } else {
                ComMenuSePlay(MENU_SOUND_REFUSE);
            }
        } else {
            ComMenuSePlay(MENU_SOUND_REFUSE);
        }
    }

    if (BoardModeChangeKey() != 0) {
        PersonalBoardLimmitCheck();
        ComMenuSePlay(MENU_SOUND_CURSOR);
    }

    // Debug shortcut: dumps the held item.
    if (DebugMode && GamePad.Down2(PAD_UP)) {
        std::println("------nowHaveData---------");
        std::println("flag   = {}", ShopHaveItemPt->slot_state);
        std::println("mode = {}", ShopHaveItemPt->from_page);
        std::println("listno = {}", ShopHaveItemPt->item_no);
        std::println("select = {}", ShopHaveItemPt->from_slot);
        std::println("pos = {}", ShopHaveItemPt->last_slot);
        std::println("listno = {}", ShopHaveItemPt->item_no);

        if (0 <= ShopHaveItemPt->item_no && ShopHaveItemPt->item_no < ITEM_ATTACH_START) {
            std::println("wepIndex = {}", ShopHaveWepPt->item_no);
        }
    }
}

void ShopSwapHeldGood(SHOP_ITEMLIST *good) {
    MENU_ITEMDATA swap_data[2];

    memset(swap_data, 0, sizeof(swap_data));
    int held_kind;
    int good_kind = WhatIsKindofItem(good->item_no);

    switch (good_kind) {
        case BOARD_PAGE_ITEM:
            swap_data[0].volume = good->data.volume;
            break;
        case BOARD_PAGE_WEAPON:
            memcpy(&swap_data[0], &good->data, sizeof(WEAPON_HAVE));
            break;
        case BOARD_PAGE_ATTACH:
            memcpy(&swap_data[0], &good->data, sizeof(ATTACH_LIST));
            break;
    }

    held_kind = WhatIsKindofItem(ShopHaveItemPt->item_no);

    switch (held_kind) {
        case BOARD_PAGE_ITEM:
            swap_data[1].volume = ShopHaveItemPt->volume;
            break;
        case BOARD_PAGE_WEAPON:
            memcpy(&swap_data[1], ShopHaveWepPt, sizeof(WEAPON_HAVE));
            break;
        case BOARD_PAGE_ATTACH:
            memcpy(&swap_data[1], ShopHaveAttachPt, sizeof(ATTACH_LIST));
            break;
    }

    switch (good_kind) {
        case BOARD_PAGE_ITEM:
            ShopHaveItemPt->volume = swap_data[0].volume;
            break;
        case BOARD_PAGE_WEAPON:
            memcpy(ShopHaveWepPt, &swap_data[0], sizeof(WEAPON_HAVE));
            break;
        case BOARD_PAGE_ATTACH:
            memcpy(ShopHaveAttachPt, &swap_data[0], sizeof(ATTACH_LIST));
            break;
    }

    switch (held_kind) {
        case BOARD_PAGE_ITEM:
            good->data.volume = swap_data[1].volume;
            break;
        case BOARD_PAGE_WEAPON:
            memcpy(&good->data, &swap_data[1], sizeof(WEAPON_HAVE));
            break;
        case BOARD_PAGE_ATTACH:
            memcpy(&good->data, &swap_data[1], sizeof(ATTACH_LIST));
            break;
    }
}

int ShopHeldInfo() {
    return ShopHaveItemPt->slot_state;
}

} // namespace

int ItemShopKey2() {
    int           held_info;
    s32          *slot;
    int           result = 0;
    MENU_ITEMDATA record;

    if (ShopMenu.ready == 0) {
        if (ReadBGSync() == 0) {
            ShopTextureLoadFix();
            ShopPersonReadStart(SHOP_KIND_ITEM, ShopMenu.shop_no);
        }
    } else {
        switch (ShopMenu.talk_mode) {
            case SHOP_TALK_FADE_IN:
                ShopMenu.alpha += 8;

                if (ShopMenu.alpha >= 0x80) {
                    ShopMenu.alpha = 0x80;
                }

                if (ShopMenu.step_count > 20 && ShopMenu.ready != 0 && ShopMenu.alpha >= 0x80) {
                    ShopMenu.talk_mode = SHOP_TALK_NONE;
                }

                break;
            case SHOP_TALK_FADE_OUT:
                ShopMenu.alpha -= 8;

                if (ShopMenu.alpha <= 0) {
                    ShopMenu.alpha = 0;
                }

                if (ShopMenu.step_count > 26 && ShopMenu.alpha <= 0) {
                    result = 1;
                }

                break;
            case SHOP_TALK_SELL_PROMPT:
                if (GamePad.Down(PAD_TRIANGLE | PAD_CROSS) != 0) {
                    s16          cursor = ShopMenu.board.cursor;
                    int          item_no;
                    int          money;
                    s32         *info;
                    WEAPON_HAVE *weapon;

                    switch (ShopMenu.board.page) {
                        case BOARD_PAGE_ITEM: {
                            ITEM_PACK *pack = &ShopUserStatusPt->item_pack;
                            item_no = pack->item[cursor];
                            pack->item[cursor] = -1;
                            pack->item_vol[cursor] = 0;
                            info = ItemBoardInfo;
                            break;
                        }
                        case BOARD_PAGE_ATTACH: {
                            ATTACH_LIST *list = &(reinterpret_cast<ATTACH_LIST *>(ShopUserStatusPt->consumable_items))[cursor];
                            item_no = list->item_no;
                            memset(list, 0, sizeof(ATTACH_LIST));
                            info = AttachBoardInfo;
                            break;
                        }
                        case BOARD_PAGE_WEAPON: {
                            CUserStatus *status = ShopUserStatusPt;
                            WEAPON_HAVE *row;
                            weapon = &(row = status->chara_weapons[cursor / 10])[cursor % 10];
                            item_no = weapon->item_no;
                            info = WeaponBoardInfo[0];
                            break;
                        }
                    }

                    money = CalItemMoney(item_no, 1);

                    if (item::KindOf(item_no) == item::Kind::Weapon) {
                        money += WeaponCalMoney(weapon, 1);
                        memset(weapon, 0, sizeof(WEAPON_HAVE));
                    }

                    CUserStatus *status = ShopUserStatusPt;
                    int          total = status->money + money;

                    if (total >= 0xFFFF) {
                        status->money = 0xFFFF;
                    } else {
                        status->money = total;
                    }

                    info[cursor] = SHOP_SLOT_EMPTY;
                    ShopMenu.talk_mode = SHOP_TALK_NONE;
                    ComMenuSePlay(SE_PURCHASE);
                } else if (GamePad.Down(PAD_CIRCLE) != 0) {
                    ShopMenu.talk_mode = SHOP_TALK_NONE;
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                }

                break;
            case SHOP_TALK_BUY_PROMPT:
                if (CommonMenuMes1.mes_made != 0x4B4) {
                    CommonMenuMes1.MakeMesWin(0x4B4);
                }

                if (GamePad.Down(PAD_TRIANGLE | PAD_CROSS) != 0) {
                    int item_no = ShopListPt[ShopMenu.board.cursor].item_no;
                    ShopDataMoveFinish();
                    int  price = CalItemMoney(item_no, 0);
                    int  page = WhatIsKindofItem(item_no);
                    int  space = GetBoardSpace(item_no, &page);
                    s32 *info;
                    int  icon = space - ShopMenu.board.top_row * 5;

                    switch (page) {
                        case BOARD_PAGE_ITEM:
                            record.volume = ShopListPt[ShopMenu.board.cursor].data.volume;
                            info = ItemBoardInfo;
                            break;
                        case BOARD_PAGE_WEAPON:
                            memcpy(&record, &ShopListPt[ShopMenu.board.cursor].data, sizeof(WEAPON_HAVE));
                            info = WeaponBoardInfo[0];
                            break;
                        case BOARD_PAGE_ATTACH:
                            memcpy(&record, &ShopListPt[ShopMenu.board.cursor].data, sizeof(ATTACH_LIST));
                            info = AttachBoardInfo;
                            break;
                    }

                    ShopMenu.board.page = page;
                    int row = ShopMenu.board.cursor / 5 - ShopMenu.stock_top_row;
                    const ui::node::Rect2 from = ShopPlace(true, "stock_start");
                    int                   x = ShopMenu.board.cursor % 5 * 0x28 + static_cast<int>(from.x);
                    int                   y = row * 0x28 + static_cast<int>(from.y);
                    ShopDataMove.IconMoveTarSet(space, icon, item_no, &record, x, y, 0);

                    if (icon < 0 || icon >= 20) {
                        ShopDataMove.IconAutoMove(ChargeOrShopFlag, 1);
                        ShopDataMoveClear();
                    }

                    info[space] = SHOP_SLOT_PLAYER_ITEM;
                    PersonalBoardLimmitCheck();
                    ShopSpecialFunc();
                    CUserStatus *status = ShopUserStatusPt;
                    int          money = status->money;

                    if (money - price >= 0xFFFF) {
                        status->money = 0xFFFF;
                    } else {
                        status->money += -price;
                    }

                    SetItemShopTalkMode(SHOP_TALK_NONE, SHOP_MSG_IDLE);
                    ComMenuSePlay(SE_PURCHASE);
                } else if (GamePad.Down(PAD_CIRCLE) != 0) {
                    SetItemShopTalkMode(SHOP_TALK_NONE, SHOP_MSG_IDLE);
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                }

                break;
            case SHOP_TALK_DEAL_PENDING:
            case SHOP_TALK_INVENTORY_OVERFLOW:
                CommonMenuMes3.page_arrow = true;

                if (GamePad.Down(PAD_CROSS) != 0) {
                    SetItemShopTalkMode(SHOP_TALK_NONE, SHOP_MSG_IDLE);
                    ComMenuSePlay(MENU_SOUND_CONFIRM);
                    CommonMenuMes3.page_arrow = false;
                } else if (GamePad.Down(PAD_CIRCLE) != 0) {
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                    CommonMenuMes3.page_arrow = false;
                    SetItemShopTalkMode(SHOP_TALK_NONE, SHOP_MSG_IDLE);
                    ShopCancelGoodReturn2();
                }

                break;
            case SHOP_TALK_CANNOT_SELL:
            case SHOP_TALK_WEAPON_EQUIPPED:
                if (GamePad.Down(PAD_CIRCLE | PAD_CROSS) != 0) {
                    ShopMenu.talk_mode = SHOP_TALK_NONE;
                    int item_no = ShopHaveItemPt->item_no;
                    int page;
                    int space = GetBoardSpace(item_no, &page);

                    if (space < 0) {
                        ComMenuSePlay(MENU_SOUND_REFUSE);
                    } else {
                        CUserStatus *status = ShopUserStatusPt;
                        ITEM_PACK   *pack = &status->item_pack;
                        auto        *attach = reinterpret_cast<ATTACH_LIST *>(status->consumable_items);

                        switch (page) {
                            case BOARD_PAGE_ITEM:
                                pack->item[space] = item_no;
                                pack->item_vol[space] = ShopHaveItemPt->volume;
                                break;
                            case BOARD_PAGE_WEAPON: {
                                int          chara = space / 10;
                                int          slot = space % 10;
                                WEAPON_HAVE *row = status->chara_weapons[chara];
                                WEAPON_HAVE *weapon = &row[slot];
                                memcpy(weapon, ShopHaveWepPt, sizeof(WEAPON_HAVE));
                                weapon->item_no = item_no;

                                if (ShopMenu.board.held_equipped_slot >= 0) {
                                    ShopUserStatusPt->equipped_weapon_slot[chara] = slot;
                                    ShopMenu.board.held_equipped_slot = -1;
                                }

                                break;
                            }
                            case BOARD_PAGE_ATTACH: {
                                ATTACH_LIST *list = &attach[space];
                                memcpy(list, ShopHaveAttachPt, sizeof(ATTACH_LIST));
                                list->item_no = item_no;
                                break;
                            }
                        }

                        InitAllHaveData();
                        ComMenuSePlay(MENU_SOUND_REFUSE);
                    }
                }

                break;
            case SHOP_TALK_GREETING:
                if (GamePad.Down(PAD_CIRCLE | PAD_CROSS | PAD_DPAD) != 0) {
                    ShopMenu.talk_mode = SHOP_TALK_NONE;
                    CommonMenuMes3.page_arrow = false;
                }

                break;
            case SHOP_TALK_UNK_9:
            case SHOP_TALK_NO_SPACE:
            case SHOP_TALK_UNK_10:
            case SHOP_TALK_DEAL_DONE:
            case SHOP_TALK_NOT_ENOUGH_MONEY:
            case SHOP_TALK_TOO_MUCH_MONEY:
            case SHOP_TALK_NOTHING_MARKED:
                CommonMenuMes3.page_arrow = true;

                if (GamePad.Down(PAD_CIRCLE | PAD_CROSS) != 0) {
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                    SetItemShopTalkMode(SHOP_TALK_NONE, SHOP_MSG_IDLE);
                    CommonMenuMes3.page_arrow = false;
                }

                break;
            case SHOP_TALK_GOODBYE:
                CommonMenuMes3.page_arrow = true;

                if (GamePad.Down(PAD_CIRCLE | PAD_CROSS) != 0) {
                    ShopMenu.talk_mode = SHOP_TALK_FADE_OUT;
                    ShopMenu.step_count = 0;
                    CommonMenuMes3.page_arrow = false;
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                }

                break;
            case SHOP_TALK_LEAVE_PROMPT:
                CommonMenuMes3.page_arrow = true;

                if (GamePad.Down(PAD_CROSS) != 0) {
                    SetItemShopTalkMode(SHOP_TALK_NONE, SHOP_MSG_IDLE);
                    CommonMenuMes3.page_arrow = false;
                    ComMenuSePlay(MENU_SOUND_CONFIRM);
                } else if (GamePad.Down(PAD_CIRCLE) != 0) {
                    SetItemShopTalkMode(SHOP_TALK_GOODBYE, SHOP_MSG_TALKING);
                    CommonMenuMes3.page_arrow = false;
                    ComMenuSePlay(MENU_SOUND_CONFIRM);
                }

                break;
            case SHOP_TALK_CONFIRM_DEAL:
                if (GamePad.Down(PAD_CROSS) != 0) {
                    SetItemShopTalkMode(SHOP_TALK_DEAL_DONE, SHOP_MSG_TALKING);
                    IncludeBuyItem2();
                    ComMenuSePlay(SE_PURCHASE);
                } else if (GamePad.Down(PAD_CIRCLE) != 0) {
                    SetItemShopTalkMode(SHOP_TALK_NONE, SHOP_MSG_IDLE);
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                }

                break;
            case SHOP_TALK_NONE: {
                if (ShopMenu.person_state == 0) {
                    ShopMenu.person_state = ShopPersonBuild(SHOP_KIND_ITEM, ShopMenu.shop_no);
                }

                int cursor = ShopMenu.board.cursor;
                int old_page = ShopMenu.board.page;

                switch (ShopMenu.side) {
                    case SHOP_SIDE_CHECK_BUTTON:
                        CheckSideKey2();
                        break;
                    case SHOP_SIDE_STOCK:
                        ItemShopSelectKey2();
                        break;
                    case SHOP_SIDE_PERSONAL: {
                        int board_exit = PersonalBoardKey();

                        if (board_exit == 0 && GamePad.Down(PAD_CROSS) != 0) {
                            int             pos;
                            int             slot_info;
                            PERSONAL_BOARD *board = &ShopMenu.board;
                            int             held_info = ShopHeldInfo();

                            switch (board->cursor_area) {
                                case PERSONAL_BOARD_AREA_TRASH: {
                                    ComMenuSePlay(MENU_SOUND_REFUSE);
                                    s16 held = ShopHaveItemPt->item_no;

                                    if (held >= ITEM_ATTACH_START && held_info != SHOP_SLOT_SHOP_GOOD && IsEnableTrushThrow(held) != 0) {
                                        board->trash_anim = 1;
                                        board->trash_frame = 0;
                                        ShopHaveItemPt->item_no = 0;
                                    }

                                    break;
                                }
                                case PERSONAL_BOARD_AREA_CELLS: {
                                    s32 *info;
                                    pos = ShopMenu.board.cursor;

                                    switch (ShopMenu.board.page) {
                                        case BOARD_PAGE_ITEM:
                                            info = ItemBoardInfo;
                                            break;
                                        case BOARD_PAGE_WEAPON:
                                            info = WeaponBoardInfo[0];
                                            break;
                                        case BOARD_PAGE_ATTACH:
                                            info = AttachBoardInfo;
                                            break;
                                    }

                                    slot_info = info[pos];

                                    if (ShopMenu.board.page == BOARD_PAGE_WEAPON && held_info == SHOP_SLOT_SHOP_GOOD && (ShopHaveItemPt->item_no == ITEM_REPAIR_POWDER || ShopHaveItemPt->item_no == ITEM_POWERUP_POWDER)) {
                                        ComMenuSePlay(MENU_SOUND_REFUSE);
                                    } else if (PersonalBoardItemGetorSwap(pos) != 1) {
                                        ComMenuSePlay(MENU_SOUND_REFUSE);
                                    } else {
                                        ShopHaveItemPt->slot_state = slot_info;
                                        info[pos] = held_info;

                                        if (ShopHaveItemPt->item_no < ITEM_ATTACH_START) {
                                            InitAllHaveData();
                                            ShopMenu.board.held_equipped_slot = -1;
                                        } else {
                                            ShopHaveItemPt->last_slot = pos;
                                        }

                                        ComMenuSePlay(MENU_SOUND_CONFIRM);
                                    }

                                    break;
                                }
                            }
                        } else if (board_exit == 0 && GamePad.Down(PAD_TRIANGLE) != 0) {
                            ShopMenu.key_used = 1;

                            if (ShopHaveItemPt->item_no >= ITEM_ATTACH_START) {
                                ComMenuSePlay(MENU_SOUND_REFUSE);
                                return 0;
                            }

                            int  target = SearchBoardNowPosItemExist(ShopMenu.board.page, ShopMenu.board.cursor);
                            s32 *slot;

                            switch (ShopMenu.board.page) {
                                case BOARD_PAGE_ITEM:
                                    slot = &ItemBoardInfo[ShopMenu.board.cursor];
                                    break;
                                case BOARD_PAGE_ATTACH:
                                    slot = &AttachBoardInfo[ShopMenu.board.cursor];
                                    break;
                                case BOARD_PAGE_WEAPON:
                                    slot = &WeaponBoardInfo[0][ShopMenu.board.cursor];
                                    break;
                            }

                            if (*slot == SHOP_SLOT_SHOP_GOOD) {
                                ComMenuSePlay(MENU_SOUND_REFUSE);
                            } else {
                                int enable = IsEnableCharge(target);

                                if (enable != 0) {
                                    if (item::KindOf(target) == item::Kind::Item) {
                                        ITEM_DATA *data = GetItemData(target);

                                        if (data != nullptr && ((data->kind_flags & 0x10) || ShopHaveItemPt->item_no == ITEM_FISHING_ROD)) {
                                            enable = false;
                                            SetItemShopTalkMode(SHOP_TALK_CANNOT_SELL, SHOP_MSG_TALKING);
                                        }
                                    }

                                    if (item::KindOf(target) == item::Kind::Weapon) {
                                        int chara = ShopMenu.board.cursor / 10;

                                        if (chara == IsDefaultWeapon(target)) {
                                            SetItemShopTalkMode(SHOP_TALK_CANNOT_SELL, SHOP_MSG_TALKING);
                                            enable = false;
                                        }

                                        if (WeaponSealed(target)) {
                                            SetItemShopTalkMode(SHOP_TALK_CANNOT_SELL, SHOP_MSG_TALKING);
                                            enable = false;
                                        }

                                        int          owner = ShopMenu.board.cursor / 10;
                                        CUserStatus *status = ShopUserStatusPt;
                                        s8           slot = status->equipped_weapon_slot[owner];

                                        if (ShopMenu.board.cursor % 10 == slot) {
                                            enable = false;
                                            SetItemShopTalkMode(SHOP_TALK_WEAPON_EQUIPPED, SHOP_MSG_TALKING);
                                        }
                                    }
                                } else {
                                    SetItemShopTalkMode(SHOP_TALK_CANNOT_SELL, SHOP_MSG_TALKING);
                                }

                                int money;
                                int wallet = ShopUserStatusPt->money;
                                money = CalItemMoney(target, 1);

                                if (item::KindOf(target) == item::Kind::Weapon) {
                                    money += WeaponCalMoney(&ShopWeaponRow(ShopUserStatusPt, ShopMenu.board.cursor / 10)[ShopMenu.board.cursor % 10], 1);
                                }

                                if (money <= 0) {
                                    money = 1;
                                }

                                if (wallet + money > 0xFFFF) {
                                    SetItemShopTalkMode(SHOP_TALK_TOO_MUCH_MONEY, SHOP_MSG_TALKING);
                                    enable = false;
                                }

                                if (target < ITEM_ATTACH_START) {
                                    ComMenuSePlay(MENU_SOUND_REFUSE);
                                } else if (enable != 0) {
                                    ShopMenu.talk_mode = SHOP_TALK_SELL_PROMPT;
                                    ComMenuSePlay(MENU_SOUND_CONFIRM);
                                } else {
                                    ComMenuSePlay(MENU_SOUND_REFUSE);
                                }
                            }
                        }

                        if (board_exit != 0) {
                            ShopMenu.side = SHOP_SIDE_STOCK;
                            ShopMenu.board.cursor = (ShopMenu.stock_top_row + (ShopMenu.board.cursor / 5 - ShopMenu.board.top_row)) * 5 + 4;
                        }

                        break;
                    }
                }

                if (ShopMenu.key_used == 0 && GamePad.Down(PAD_CIRCLE) != 0) {
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                    s16 held = ShopHaveItemPt->item_no;

                    if (held < ITEM_ATTACH_START) {
                        if (ShopMenu.side == SHOP_SIDE_CHECK_BUTTON) {
                            CommonMenuMes3.mes_made = -1;
                            ShopMenu.msg_mode = SHOP_MSG_TALKING;
                            int flags = CheckBuyItemFunc2();

                            if (flags & 1) {
                                ShopMenu.talk_mode = SHOP_TALK_LEAVE_PROMPT;
                            }

                            if (flags & 6) {
                                ShopMenu.talk_mode = SHOP_TALK_DEAL_PENDING;
                                ShopMenu.side = SHOP_SIDE_CHECK_BUTTON;
                            }

                            if (flags & 8) {
                                ShopMenu.talk_mode = SHOP_TALK_INVENTORY_OVERFLOW;
                            }
                        } else {
                            ShopMenu.side = SHOP_SIDE_CHECK_BUTTON;
                        }
                    } else {
                        held_info = ShopHaveItemPt->slot_state;
                        s32 *info;

                        switch (held_info) {
                            case SHOP_SLOT_SHOP_GOOD: {
                                int free = -1;

                                for (int i = 0; i < 30; i++) {
                                    if (ShopBoardInfo[i] == SHOP_SLOT_EMPTY) {
                                        free = i;
                                        break;
                                    }
                                }

                                if (free < 0) {
                                    ComMenuSePlay(MENU_SOUND_REFUSE);
                                } else {
                                    SHOP_ITEMLIST *good = &ShopListPt[free];
                                    ShopSwapHeldGood(good);
                                    MenuDataSwap(&ShopHaveItemPt->slot_state, &ShopBoardInfo[free]);
                                    MenuDataSwap(&ShopHaveItemPt->item_no, &good->item_no);
                                }

                                break;
                            }
                            case SHOP_SLOT_PLAYER_ITEM: {
                                int page = WhatIsKindofItem(held);

                                switch (page) {
                                    case BOARD_PAGE_ITEM:
                                        info = ItemBoardInfo;
                                        break;
                                    case BOARD_PAGE_WEAPON:
                                        info = WeaponBoardInfo[0];
                                        break;
                                    case BOARD_PAGE_ATTACH:
                                        info = AttachBoardInfo;
                                        break;
                                }

                                int space = GetBoardSpace(held, &page);
                                int max = PersonalRetMax(page);

                                if (space < 0 || max <= space) {
                                    ComMenuSePlay(MENU_SOUND_REFUSE);
                                } else {
                                    slot = &info[space];
                                    int slot_info = *slot;
                                    ShopHaveItemPt->from_page = page;
                                    ShopHaveItemPt->from_slot = space;
                                    int equipped = ShopMenu.board.held_equipped_slot;
                                    int item_no = ShopHaveItemPt->item_no;
                                    PersonalBoardItemCancel();

                                    if (0 <= equipped) {
                                        int chara = WhoIsWeaponEquip(item_no);
                                        ShopUserStatusPt->equipped_weapon_slot[chara] = space % 10;
                                    }

                                    ShopHaveItemPt->slot_state = slot_info;
                                    *slot = held_info;
                                }

                                break;
                            }
                        }
                    }
                } else if (GamePad.Down(PAD_SQUARE) != 0) {
                    switch (ShopMenu.board.page) {
                        case BOARD_PAGE_ITEM: {
                            ITEM_PACK *pack = &ShopUserStatusPt->item_pack;
                            SeitonShopItemBoard(pack);
                            SetMenuTrushMark(pack);
                            break;
                        }
                        case BOARD_PAGE_ATTACH:
                            SeitonShopAttachBoard(reinterpret_cast<ATTACH_LIST *>(ShopUserStatusPt->consumable_items));
                            break;
                    }

                    ComMenuSePlay(MENU_SOUND_CONFIRM);
                }

                // Debug shortcuts: add or take Gilda, and dump the shop board.
                if (GamePad.On2(PAD_TRIANGLE)) {
                    CUserStatus *status = ShopUserStatusPt;
                    int          total = status->money + 1000;

                    if (total >= 0xFFFF) {
                        status->money = 0xFFFF;
                    } else {
                        status->money = total;
                    }
                }

                if (GamePad.On2(PAD_CROSS)) {
                    CUserStatus *status = ShopUserStatusPt;
                    int          money = status->money;

                    if (money - 1000 >= 0xFFFF) {
                        status->money = 0xFFFF;
                    } else {
                        status->money += -1000;
                    }
                }

                if (GamePad.Down2(PAD_R1)) {
                    for (int i = 0; i < 30; i++) {
                        std::println(" {} \tis \t\t{}", i, ShopBoardInfo[i]);
                    }
                }

                if (GamePad.Down2(PAD_R2)) {
                    int capacity[3] = {100, 60, 40};
                    int max;

                    switch (ShopMenu.board.page) {
                        case BOARD_PAGE_ITEM:
                            max = capacity[0];
                            break;
                        case BOARD_PAGE_WEAPON:
                            max = capacity[1];
                            break;
                        case BOARD_PAGE_ATTACH:
                            max = capacity[2];
                            break;
                    }
                }

                if (cursor != ShopMenu.board.cursor || old_page != ShopMenu.board.page) {
                    ComMenuSePlay(MENU_SOUND_CURSOR);
                }

                int mes_no = 0;
                int value = 0;
                int name_mes = -1;

                if (ShopHaveItemPt->item_no >= ITEM_ATTACH_START) {
                    COM_ITEM_INFO *item_info = GetCommonItemInfo(ShopHaveItemPt->item_no);
                    mes_no = item_info != nullptr ? item_info->msg + 500 : mes_no;
                    value = GetAttachVolumeForMsg(ShopHaveAttachPt);

                    if (ShopHaveItemPt->item_no == ITEM_ATTACH_SYNTHESIS_SPHERE) {
                        name_mes = GetWeaponMsgNo2(ShopHaveAttachPt->sphere_weapon_no);
                    }
                }

                int          item_no = -1;
                int          pos = ShopMenu.board.cursor;
                ATTACH_LIST *list;

                switch (ShopMenu.side) {
                    case SHOP_SIDE_CHECK_BUTTON:
                        mes_no = 0x4B3;
                        break;
                    case SHOP_SIDE_STOCK:
                        item_no = ShopListPt[pos].item_no;

                        if (item::KindOf(item_no) == item::Kind::Weapon) {
                            value = ShopListPt[pos].data.weapon.level;
                        }

                        if (item::AttachmentRoll(item_no) >= 0) {
                            list = &ShopListPt[pos].data.attach;
                            value = GetAttachVolumeForMsg(list);
                        }

                        if (item_no == ITEM_ATTACH_SYNTHESIS_SPHERE) {
                            name_mes = GetWeaponMsgNo2(ShopListPt[pos].data.attach.sphere_weapon_no);
                            value = ShopListPt[pos].data.attach.sphere_level;
                        }

                        break;
                    case SHOP_SIDE_PERSONAL:
                        switch (ShopMenu.board.page) {
                            case BOARD_PAGE_ITEM: {
                                ITEM_PACK *pack = &ShopUserStatusPt->item_pack;
                                item_no = pack->item[pos];
                                break;
                            }
                            case BOARD_PAGE_WEAPON: {
                                CUserStatus *status = ShopUserStatusPt;
                                WEAPON_HAVE *row;
                                WEAPON_HAVE *weapon = &(row = status->chara_weapons[pos / 10])[pos % 10];
                                item_no = weapon->item_no;
                                value = weapon->level;
                                break;
                            }
                            case BOARD_PAGE_ATTACH: {
                                list = &(reinterpret_cast<ATTACH_LIST *>(ShopUserStatusPt->consumable_items))[pos];

                                if (list != nullptr) {
                                    item_no = list->item_no;

                                    if (item_no > 0) {
                                        value = GetAttachVolumeForMsg(list);

                                        if (list->item_no == ITEM_ATTACH_SYNTHESIS_SPHERE) {
                                            name_mes = GetWeaponMsgNo2(list->sphere_weapon_no);
                                        }
                                    }
                                }

                                break;
                            }
                        }

                        break;
                }

                if (item_no >= ITEM_ATTACH_START) {
                    COM_ITEM_INFO *item_info = GetCommonItemInfo(item_no);

                    if (item_info != nullptr) {
                        mes_no = item_info->msg + 500;
                    }
                }

                if (CommonMenuMes2.mes_made != mes_no || (name_mes > 0 && CommonMenuMes2.mes_no[0] != name_mes + 100) || CommonMenuMes2.value != value) {
                    CommonMenuMes2.value_signed = true;
                    CommonMenuMes2.value_show = false;
                    CommonMenuMes2.value = value;

                    if (name_mes > 0) {
                        CommonMenuMes2.mes_no[0] = name_mes + 100;
                    }

                    if (mes_no <= 500) {
                        mes_no = 0;
                    }

                    CommonMenuMes2.mes_made = -1;
                    CommonMenuMes2.MakeMesWin(mes_no);
                }

                break;
            }
        }
    }

    return result;
}

namespace {

// The help window beside a scene's boards (game:help_window) at `under` in its values, and its words in it, whose place in the document is `message`:
// where the document has them, but for the languages whose window stands elsewhere.
void SetMenuHelp(ui::node::ScreenValues &values, const std::string &under, const ui::node::Rect2 &message, float win_x, float win_y, float width, float height) {
    const int x = static_cast<int>(win_x) - 318;
    const int y = static_cast<int>(win_y) - 352;
    int       text_x = 0;
    int       text_y = 0;
    SetHelpWindow(values, under, x, y, width, height, 0x80);
    GetMainMenuRightHelpMsgLangOffset(text_x, text_y);
    CommonMenuMes2.text_x = static_cast<int>(message.x) + x + text_x - 20;
    CommonMenuMes2.text_y = static_cast<int>(message.y) + y + text_y - 12;
}

} // namespace

void SetPriceTag(ui::node::ScreenValues &values, const std::string &under, bool sold, int money, int x, int y) {
    values.Set(under + "position", ui::node::Vec2{static_cast<float>(x), static_cast<float>(y)});
    values.Set(under + "sold", sold ? 1.0 : 0.0);
    values.Set(under + "money", static_cast<double>(money));
}

void SetShopTickets(ui::node::ScreenValues &values, const std::string &under, int x, int y, int above, int count, int top, int bottom,
                    const std::function<int(int)> &ticket) {
    int first = 0;
    while (first * 5 < count && y + first * 0x28 + 0x24 <= top) {
        first++;
    }

    // The grid's values, named once for each place it stands in.
    struct Cell {
        std::string marked, sold, cut;
    };
    struct Row {
        std::string         cells;
        std::array<Cell, 5> cell;
    };
    static std::map<std::string, std::array<Row, 6>, std::less<>> all;
    auto                                                          found = all.find(under);
    if (found == all.end()) {
        found = all.emplace(under, std::array<Row, 6>{}).first;
        for (std::size_t row = 0; row < found->second.size(); row++) {
            Row &names = found->second[row];
            names.cells = std::format("{}rows.{}.cells", under, row);
            for (std::size_t i = 0; i < names.cell.size(); i++) {
                const std::string cell = std::format("{}.{}.", names.cells, i);
                names.cell[i] = {cell + "marked", cell + "sold", cell + "cut"};
            }
        }
    }

    std::size_t shown = 0;
    for (int row = first; row * 5 < count && y + row * 0x28 + 0x18 < bottom && shown < found->second.size(); row++, shown++) {
        const Row &names = found->second[shown];
        values.Set(names.cells, 5.0);
        for (int i = 0; i < 5; i++) {
            const Cell &cell = names.cell[static_cast<std::size_t>(i)];
            const int   kind = ticket(row * 5 + i);
            values.Set(cell.marked, kind >= 0);
            values.Set(cell.sold, kind > 0 ? 1.0 : 0.0);
            values.Set(cell.cut, ui::node::Vec2{static_cast<float>(top), static_cast<float>(bottom)});
        }
    }

    values.Set(under + "position", ui::node::Vec2{static_cast<float>(x), static_cast<float>(y + first * 0x28 - above)});
    values.Set(under + "rows", static_cast<double>(shown));
}

void SetShopBalance(ui::node::ScreenValues &values, const std::string &under, int balance) {
    // In its own digits for each: nothing, owed, or coming to the player.
    values.Set(under + "amount", static_cast<double>(abs(balance)));
    values.Set(under + "sign", balance < 0 ? 1.0 : balance > 0 ? 2.0 : 0.0);
    values.Set(under + "before", ui::node::Vec2{static_cast<float>(0x54 - GetNumberKeta(abs(balance)) * 11), 7.0f});
    values.Set(under + "owes", balance < 0);
    values.Set(under + "gets", balance > 0);
}

namespace {

// The pictures of the game behind the shops, brighter as they open and close.
int ShopBackdrop(int leaving) {
    switch (ShopMenu.talk_mode) {
        case SHOP_TALK_FADE_IN:
            return std::clamp(0x80 - ShopMenu.step_count * 3, 0x40, 0x80);
        case SHOP_TALK_FADE_OUT:
            return std::clamp(ShopMenu.step_count * leaving + 0x40, 0x40, 0x80);
        default:
            return 0x40;
    }
}

// Where a shop's own board's first row stands this tick, easing to where its top row puts it.
int EaseStock(int y) {
    const int target = y + 6 - ShopMenu.stock_top_row * 0x28;
    ShopMenu.stock_y += (static_cast<float>(target) - ShopMenu.stock_y) / 4.0f;
    return static_cast<int>(ShopMenu.stock_y);
}

// The arrows over the board the cursor is on, which turn its page.
void SetShopArrows(ui::node::ScreenValues &values, bool shown) {
    values.Set("has_stock_arrows", shown && ShopMenu.side == SHOP_SIDE_STOCK);
    values.Set("has_own_arrows", shown && ShopMenu.side == SHOP_SIDE_PERSONAL);
    SetPageArrows(values, "stock_arrows.", 0x42, 0xD8);
    SetPageArrows(values, "own_arrows.", 0x42, 0xE6);
}

// The shops' cursor, easing to what it's on: its frame, what it holds, and the hand; `select` 1 over something to take, 2 holding it.
void SetShopCursor(ui::node::ScreenValues &values, bool item_shop, int select) {
    const bool        on_button = ShopMenu.side == SHOP_SIDE_CHECK_BUTTON;
    const std::string side = ShopMenu.side == SHOP_SIDE_PERSONAL ? "own" : "stock";
    const auto        place = [item_shop](std::string_view path) { return ShopPlace(item_shop, path); };
    ui::node::Rect2   hand = place(side + "_hand");
    ui::node::Rect2   frame = place(side + "_cursor");

    if (on_button) {
        hand = place("button_hand");
        frame = place("button_cursor");
    } else if (ShopMenu.board.cursor_area == PERSONAL_BOARD_AREA_TRASH) {
        hand = place("trash_hand");
        frame = place("trash_cursor");
    } else {
        const int   top_row = ShopMenu.side == SHOP_SIDE_PERSONAL ? ShopMenu.board.top_row : static_cast<int>(ShopMenu.stock_top_row);
        const float across = static_cast<float>(ShopMenu.board.cursor % 5 * 0x28);
        const float down = static_cast<float>(std::clamp(ShopMenu.board.cursor / 5 - top_row, 0, 3) * 0x28);
        hand.x += across;
        hand.y += down;
        frame.x += across;
        frame.y += down;
    }

    SetCursorFrame(values, "cursor.frame.", frame.x, frame.y, static_cast<int>(frame.w), static_cast<int>(frame.h), 0, StayTex, 0x80);

    if (select != 0) {
        hand.x += 34.0f;
        hand.y += 20.0f;
    }

    ShopMenu.cursor_x += (hand.x - ShopMenu.cursor_x) / 4.0f;
    ShopMenu.cursor_y += (hand.y - ShopMenu.cursor_y) / 4.0f;
    const int x = static_cast<int>(ShopMenu.cursor_x);
    const int y = static_cast<int>(ShopMenu.cursor_y);
    values.Set("has_held", select == 2 && SetHeldItem(values, "held.", x, y, 0, -0xE));
    SetCursorHand(values, "cursor.hand.", x, y, 1, select * 0x20 + 0x40);
    CursorVibeCnt++;

    if (CursorVibeCnt >= 0x202FBF00) {
        CursorVibeCnt = 0;
    }
}

// The help window of a shop's under its boards.
void SetShopHelp(ui::node::ScreenValues &values, bool item_shop) {
    SetMenuHelp(values, "help.", ShopPlace(item_shop, item_shop ? "shop/help/message" : "storage/help/message"), ShopHelpWinPos[0], ShopHelpWinPos[1], ShopHelpWinW,
                ShopHelpWinH);
}

// A message of the game's at a place, its own window until message windows are on the framework.
ui::node::ScreenStep ShopMessage(ClsMes &message, int mes_no, const ui::node::Rect2 &at, int shift) {
    return ui::node::ScreenStep([&message, mes_no, at, shift](ui::node::Canvas &, const ui::node::Color &) {
        if (message.mes_made != mes_no) {
            message.MakeMesWin(mes_no);
        }

        message.stay_frame = true;
        message.text_x = static_cast<int>(at.x) + shift;
        message.text_y = static_cast<int>(at.y);
        message.Step();
        message.DrawMesWin();
    });
}

// What the shops' two scenes share about the boards: the game behind them, the keeper, and the help's words.
void SetShopSteps(ui::node::ScreenValues &values, int bright) {
    values.Set("behind", ui::node::ScreenStep([bright](ui::node::Canvas &, const ui::node::Color &) { FrameImageDraw(bright, 0x80); }));
    values.Set("is_ready", ShopMenu.ready != 0);
    values.Set("has_person", ShopMenu.person_state == 2);
    values.Set("person", ui::node::ScreenStep([](ui::node::Canvas &, const ui::node::Color &) { ShopPersonDraw(ShopMenu.shop_no); }));
    values.Set("help_text", ui::node::ScreenStep([](ui::node::Canvas &, const ui::node::Color &) {
                   MenuTextureReload(CommonMenuMes2.tex_block);
                   CommonMenuMes2.Step();
                   CommonMenuMes2.DrawMesWin();
               }));
}

// What a scene of a shop's ends with: the keeper's bubble and the fade, then retail's filter again.
void FinishShopDraw(int kind) {
    ShopModelMsgFunc(kind);
    ShopFadeoutDraw();
    setbilinear(1);
}

// The item in a cell of the storage's page, and the number or the weapon its icon shows.
BoardItem StoredItem(int cell) {
    switch (ShopMenu.board.page) {
        case BOARD_PAGE_WEAPON:
            return {cell < 30 ? ShopStockPt->weapons[cell].item_no : -1, 0};
        case BOARD_PAGE_ITEM:
            return {ShopStockPt->dungeon_items[cell], 0};
        case BOARD_PAGE_ATTACH: {
            if (cell >= 30) {
                return {};
            }
            const ATTACH_LIST &attachment = ShopStockPt->attachments[cell];
            const int          item_no = attachment.item_no;
            if (item::AttachmentRoll(item_no) >= 0) {
                return {item_no, static_cast<u8>(attachment.status[item::AttachmentRoll(item_no)])};
            }
            return {item_no, item_no == ITEM_ATTACH_SYNTHESIS_SPHERE ? static_cast<u8>(attachment.sphere_weapon_no) : 0};
        }
        default:
            return {};
    }
}

// How many of the storage's page are taken.
int StoredCount() {
    int count = 0;

    switch (ShopMenu.board.page) {
        case BOARD_PAGE_ITEM:
            for (int i = 0; i < 60; i++) {
                count += ShopStockPt->dungeon_items[i] >= ITEM_DUNGEON_START ? 1 : 0;
            }

            break;
        case BOARD_PAGE_WEAPON:
            for (int i = 0; i < 30; i++) {
                count += ShopStockPt->weapons[i].item_no >= ITEM_WEAPON_START ? 1 : 0;
            }

            break;
        case BOARD_PAGE_ATTACH:
            for (int i = 0; i < 30; i++) {
                count += ShopStockPt->attachments[i].item_no >= ITEM_ATTACH_START ? 1 : 0;
            }

            break;
        default:
            break;
    }

    return count;
}

// The storage's own board (game:storage_board).
void SetStorageBoard(ui::node::ScreenValues &values, const std::string &under, const ui::node::Rect2 &at) {
    const int x = static_cast<int>(at.x);
    const int y = static_cast<int>(at.y);
    const int page = ShopMenu.board.page;

    SetGoodsBoard(values, under, x, y, EaseStock(y), x + 0x18, 60, ChargeShopMax[page], ShopMenu.stock_scroll, ShopMenu.stock_top_row, ShopBoard, StoredItem);
    SetItemTabs(values, under + "tabs.", page, ShopBoard);
    values.Set(under + "room", static_cast<double>(ChargeShopMax[page]));
    values.Set(under + "held", static_cast<double>(StoredCount()));
}

// The item shop's board (game:shop_board), with a ticket on each of its goods.
void SetShopBoard(ui::node::ScreenValues &values, const std::string &under, const ui::node::Rect2 &at) {
    const int x = static_cast<int>(at.x);
    const int y = static_cast<int>(at.y);
    const int row_y = EaseStock(y);

    SetGoodsBoard(values, under, x, y, row_y, x + 0x16, 30, 30, ShopMenu.stock_scroll, ShopMenu.stock_top_row, ShopBoard, [](int cell) {
        const SHOP_ITEMLIST &good = ShopListPt[cell];
        BoardItem            item{good.item_no, 0};
        if (item::AttachmentRoll(good.item_no) >= 0) {
            item.number = good.data.param[item::AttachmentRoll(good.item_no) + 4];
        }
        if (good.item_no == ITEM_ATTACH_SYNTHESIS_SPHERE) {
            item.number = good.data.param[1];
        }
        return item;
    });
    // A ticket on each, but for the one under the cursor, which has its price instead.
    SetShopTickets(values, under + "tickets.", 0x16, row_y + 6, y, 30, y + 9, y + 0xA9, [](int cell) {
        const int  state = ShopBoardInfo[cell];
        const bool shown = state != SHOP_SLOT_EMPTY && ShopListPt[cell].item_no >= ITEM_ATTACH_START &&
                           !(ShopMenu.side == SHOP_SIDE_STOCK && cell == ShopMenu.board.cursor);
        return !shown ? -1 : state == SHOP_SLOT_PLAYER_ITEM ? 1 : 0;
    });

    // The button, down for a few ticks of a press.
    const bool pressed = ShopMenu.talk_mode == SHOP_TALK_BUTTON_FLASH;
    values.Set(under + "pressed", pressed ? 1.0 : 0.0);
    if (pressed && ShopMenu.step_count > 8) {
        ShopMenu.talk_mode = SHOP_TALK_NONE;
    }
}

// The tickets on the shop's goods carried to the player's board, its first cell at x and y on the screen, and the price of the one the cursor's on.
void SetBoughtTickets(ui::node::ScreenValues &values, int x, int y, int top, int bottom) {
    const int  page = ShopMenu.board.page;
    // The shop's goods on the player's board, by cell, -1 for anything else.
    const auto bought = [page](int cell) {
        switch (page) {
            case BOARD_PAGE_ITEM: {
                const int item_no = ShopUserStatusPt->item_pack.item[cell];
                return ItemBoardInfo[cell] == SHOP_SLOT_SHOP_GOOD && item_no >= ITEM_DUNGEON_START ? item_no : -1;
            }
            case BOARD_PAGE_WEAPON: {
                const int item_no = ShopUserStatusPt->chara_weapons[cell / 10][cell % 10].item_no;
                return WeaponBoardInfo[cell / 10][cell % 10] == SHOP_SLOT_SHOP_GOOD && item_no >= ITEM_WEAPON_START ? item_no : -1;
            }
            case BOARD_PAGE_ATTACH: {
                const int item_no = ShopUserStatusPt->consumable_items[cell].id;
                return AttachBoardInfo[cell] == SHOP_SLOT_SHOP_GOOD && item_no >= ITEM_ATTACH_START ? item_no : -1;
            }
            default:
                return -1;
        }
    };
    const int  count = page == BOARD_PAGE_ITEM ? 100 : page == BOARD_PAGE_WEAPON ? 60 : page == BOARD_PAGE_ATTACH ? 40 : 0;
    const int  cursor = ShopMenu.side == SHOP_SIDE_PERSONAL ? ShopMenu.board.cursor : -1;
    SetShopTickets(values, "own_tickets.", x, y, 0, count, top, bottom, [&](int cell) { return cell != cursor && bought(cell) >= 0 ? 0 : -1; });

    // The one under the cursor has its price, wherever the board has scrolled.
    const int item_no = cursor >= 0 && cursor < count ? bought(cursor) : -1;
    if (item_no >= 0) {
        const int money = CalItemMoney(item_no, 0);
        values.Set("has_own_price", true);
        SetPriceTag(values, "own_price.", false, money < 0 ? 1 : money, x + cursor % 5 * 0x28, y + cursor / 5 * 0x28);
    }
}

// The storage's boards and everything over them, in the order retail drew them, which is the order some of them change what the next show.
void SetStorage(ui::node::ScreenValues &values) {
    const ui::node::Rect2 own = ShopPlace(false, "storage/own");
    SetPersonalBoard(values, "own.", static_cast<int>(own.x), static_cast<int>(own.y), ShopMenu.board.page, 0x80);
    SetCommonTrush(values, "trash.");
    SetCommonMoneyBoard(values, "money.", ShopUserStatusPt->money);

    SetStorageBoard(values, "stock.", ShopPlace(false, "storage/stock"));

    const bool holding = ShopHaveItemPt->item_no >= ITEM_ATTACH_START;
    SetShopArrows(values, !holding);

    const bool has_cursor = ShopMenu.talk_mode != SHOP_TALK_GOODBYE && ShopMenu.talk_mode != SHOP_TALK_LEAVE_PROMPT;
    values.Set("has_cursor", has_cursor);
    if (has_cursor) {
        int select = 0;

        if (holding) {
            select = 2;
        } else if (ShopMenu.side == SHOP_SIDE_PERSONAL) {
            select = SearchBoardNowPosItemExist(ShopMenu.board.page, ShopMenu.board.cursor) > 0 ? 1 : 0;
        } else {
            select = std::min<int>(ShopStockPt->SearchSpace(ShopMenu.board.cursor, ShopMenu.board.page), 1);
        }

        SetShopCursor(values, false, select);
    }

    ShopDataMove.SetIcon(values, "is_moving", "moving.");
    ShopDataMove.IconAutoMove(ChargeOrShopFlag, 0);

    const bool putting = ShopMenu.talk_mode == SHOP_TALK_CHARGE_PUT_PROMPT;
    const bool taking = ShopMenu.talk_mode == SHOP_TALK_CHARGE_TAKE_PROMPT;
    values.Set("is_putting", putting);
    values.Set("is_taking", taking);
    values.Set("put_prompt", ShopMessage(CommonMenuMes1, 0x516, ShopPlace(false, "storage/put_prompt"), 0));
    values.Set("take_prompt", ShopMessage(CommonMenuMes1, 0x517, ShopPlace(false, "storage/take_prompt"), 0));
    if (!putting && !taking) {
        CommonMenuMes1.stay_frame = false;
    }

    SetShopHelp(values, false);
}

// What a press does on each board, its words further left in three of the languages.
void SetStorageCaption(ui::node::ScreenValues &values) {
    constexpr std::array<std::array<int, 2>, 7> kShift = {
        {{-18, 0}, {0, 0}, {0, 0}, {-60, -60}, {-10, 0}, {0, 0}, {0, 0}}
    };
    const bool shown = ShopMenu.ready != 0 && ShopHaveItemPt->item_no < ITEM_ATTACH_START;
    const bool own = ShopMenu.side == SHOP_SIDE_PERSONAL;
    const auto &shift = kShift[static_cast<std::size_t>(ShopMenu.lang)];
    values.Set("has_stock_caption", shown && !own);
    values.Set("has_own_caption", shown && own);
    values.Set("stock_caption", ShopMessage(AtoraNameMes, 0x519, ShopPlace(false, "stock_caption"), shift[0]));
    values.Set("own_caption", ShopMessage(AtoraNameMes, 0x518, ShopPlace(false, "own_caption"), shift[1]));
}

// The item shop's boards and everything over them, in the order retail drew them, which is the order some of them change what the next show.
void SetItemShop(ui::node::ScreenValues &values) {
    const ui::node::Rect2 own = ShopPlace(true, "shop/own");
    const ui::node::Rect2 stock = ShopPlace(true, "shop/stock");
    const int             own_x = static_cast<int>(own.x);
    const int             own_y = static_cast<int>(own.y);
    const int             row_y = own_y + 7 - ShopMenu.board.top_row * 0x28;

    ShopMenu.board.y += (static_cast<float>(row_y) - ShopMenu.board.y) / 4.0f;
    SetItemBoard(values, "own.", own_x, own_y, own_x + 0x14, static_cast<int>(ShopMenu.board.y), ShopMenu.board.page, 0x80);
    SetCommonTrush(values, "trash.");
    SetCommonMoneyBoard(values, "money.", ShopUserStatusPt->money);
    const int buy = BuyMoneyCheck2();
    SetShopBalance(values, "balance.", SellMoneyCheck2() - buy);
    SetShopBoard(values, "stock.", stock);
    SetShopArrows(values, true);
    ShopDataMove.SetIcon(values, "is_moving", "moving.");
    ShopDataMove.IconAutoMove(ChargeOrShopFlag, 0);

    const int cursor = ShopMenu.board.cursor;
    int       select = 0;

    if (ShopHaveItemPt->item_no >= ITEM_ATTACH_START) {
        select = 2;
    } else if (ShopMenu.side == SHOP_SIDE_PERSONAL) {
        select = SearchBoardNowPosItemExist(ShopMenu.board.page, cursor) >= ITEM_ATTACH_START ? 1 : 0;
    } else if (ShopMenu.side == SHOP_SIDE_STOCK) {
        select = ShopListPt[cursor].item_no > ITEM_ATTACH_START ? 1 : 0;
    }

    values.Set("has_cursor", true);
    SetShopCursor(values, true, select);

    // The price of what the cursor is on: the shop's, or what it gives for the player's as it asks.
    values.Set("has_price", false);
    values.Set("has_own_price", false);
    const int own_top = static_cast<int>(6.0f + ShopMenu.board.y);

    if (ShopMenu.side == SHOP_SIDE_STOCK) {
        const int item_no = ShopListPt[cursor].item_no;

        if (item_no >= ITEM_ATTACH_START) {
            const int selling = ShopBoardInfo[cursor] == SHOP_SLOT_PLAYER_ITEM ? 1 : 0;
            int       money = CalItemMoney(item_no, selling);

            if (item::KindOf(item_no) == item::Kind::Weapon) {
                money += WeaponCalMoney(&ShopListPt[cursor].data.weapon, selling);
            }

            values.Set("has_price", true);
            SetPriceTag(values, "price.", selling != 0, money < 0 ? 1 : money, static_cast<int>(stock.x) + 0x18 + cursor % 5 * 0x28,
                        static_cast<int>(6.0f + ShopMenu.stock_y + static_cast<float>(cursor / 5 * 0x28)));
        }
    } else if (ShopMenu.side == SHOP_SIDE_PERSONAL && ShopMenu.talk_mode == SHOP_TALK_SELL_PROMPT) {
        const int item_no = SearchBoardNowPosItemExist(ShopMenu.board.page, cursor);
        int       money = CalItemMoney(item_no, 1);

        if (ShopMenu.board.page == BOARD_PAGE_WEAPON && item::KindOf(item_no) == item::Kind::Weapon) {
            money += WeaponCalMoney(&ShopUserStatusPt->chara_weapons[cursor / 10][cursor % 10], 1);
        }

        values.Set("has_own_price", true);
        SetPriceTag(values, "own_price.", true, money <= 0 ? 1 : money, own_x + 0x16 + cursor % 5 * 0x28, own_top + cursor / 5 * 0x28);
    }

    SetBoughtTickets(values, own_x + 0x16, own_top, own_y + 9, own_y + 0xA9);
    SetShopHelp(values, true);
}

// What a press does where the cursor is, and the shop's two questions.
void SetItemShopWords(ui::node::ScreenValues &values) {
    const bool ready = ShopMenu.ready != 0;
    const bool buying = ready && ShopMenu.talk_mode == SHOP_TALK_BUY_PROMPT;
    const bool selling = ready && ShopMenu.talk_mode == SHOP_TALK_SELL_PROMPT;
    const int  caption = 0x4B6 + ShopMenu.side;
    // The button's is longer in Spanish.
    const int  shift = GetMenuLangFlag() == LANG_SPANISH && caption == 0x4B8 ? -0x12 : 0;

    values.Set("has_caption", ready && ShopHaveItemPt->item_no < ITEM_ATTACH_START);
    values.Set("caption", ShopMessage(AtoraNameMes, caption, ShopPlace(true, "caption"), shift));
    values.Set("is_buying", buying);
    values.Set("is_selling", selling);
    values.Set("buy_prompt", ShopMessage(CommonMenuMes1, 0x4B4, ShopPlace(true, "buy_prompt"), ShopMenu.lang == LANG_JAPANESE ? 6 : 0));
    values.Set("sell_prompt", ShopMessage(CommonMenuMes1, 0x4B5, ShopPlace(true, "sell_prompt"), 0));
    if (ready && !buying && !selling) {
        CommonMenuMes1.stay_frame = false;
    }
}

} // namespace

void DrawChargeShop() {
    ui::node::ScreenValues &values = StorageScreen().Values();

    setbilinear(0);
    MenuWorldTrans(&MenuCamera);
    SetShopSteps(values, ShopBackdrop(3));
    if (ShopMenu.ready != 0) {
        SetStorage(values);
    }
    SetStorageCaption(values);
    DrawGameScreen(StorageScreen());
    FinishShopDraw(SHOP_KIND_CHARGE);
}

void ItemShopDraw2() {
    ui::node::ScreenValues &values = ItemShopScreen().Values();

    setbilinear(0);
    MenuWorldTrans(&MenuCamera);
    SetShopSteps(values, ShopBackdrop(4));
    if (ShopMenu.ready != 0) {
        SetItemShop(values);
    }
    SetItemShopWords(values);
    DrawGameScreen(ItemShopScreen());
    FinishShopDraw(SHOP_KIND_ITEM);
}

/**
 * Returns one prize the fishing exchange offers.
 */
FISH_EXCHANGE_ITEM exitemlst[35] = {
    {ITEM_ANTIDOTE_DRINK,        5   },
    {ITEM_HOLY_WATER,            5   },
    {ITEM_SOAP,                  5   },
    {ITEM_MIGHTY_HEALING,        15  },
    {ITEM_ATTACH_DINOSLAYER,     50  },
    {ITEM_ATTACH_UNDEAD_BUSTER,  50  },
    {ITEM_ATTACH_SEA_KILLER,     50  },
    {ITEM_ATTACH_STONE_BREAKER,  50  },
    {ITEM_ATTACH_PLANT_BUSTER,   50  },
    {ITEM_ATTACH_BEAST_BUSTER,   50  },
    {ITEM_ATTACH_SKY_HUNTER,     50  },
    {ITEM_ATTACH_METALBREAKER,   50  },
    {ITEM_ATTACH_MIMIC_BREAKER,  50  },
    {ITEM_ATTACH_MAGE_SLAYER,    50  },
    {ITEM_ATTACH_GARNET,         100 },
    {ITEM_ATTACH_AMETHYST,       100 },
    {ITEM_ATTACH_AQUAMARINE,     100 },
    {ITEM_ATTACH_DIAMOND,        100 },
    {ITEM_ATTACH_EMERALD,        100 },
    {ITEM_ATTACH_PEARL,          100 },
    {ITEM_ATTACH_RUBY,           100 },
    {ITEM_ATTACH_PERIDOT,        100 },
    {ITEM_ATTACH_SAPPHIRE,       100 },
    {ITEM_ATTACH_OPAL,           100 },
    {ITEM_ATTACH_TOPAZ,          100 },
    {ITEM_ATTACH_TURQUOISE,      100 },
    {ITEM_WEAPON_TSUKIKAGE,      1100},
    {ITEM_WEAPON_MATADOR,        1400},
    {ITEM_WEAPON_MAGICAL_HAMMER, 1800},
    {ITEM_WEAPON_FAIRY_S_RING,   1300},
    {ITEM_WEAPON_SCORPION,       1400},
    {ITEM_WEAPON_BLESSING_GUN,   1500},
    {ITEM_WEAPON_MARDAN_EINS,    2500},
    {ITEM_BOMB_NUTS,             2   },
    {ITEM_POISONOUS_APPLE,       2   },
};

namespace {

FISH_EXCHANGE_ITEM *GetExchangeItemList(int index) {
    return &exitemlst[index];
}

} // namespace

int GetMardanGareyanFlag() {
    return SaveData->GetMardanGareyanFlag();
}

void SetAlreadyGetMardanWeapon(int taken) {
    SaveData->SetGameFlag(0xCA, taken);
}

void SetFishMardanGarayanNum(int count) {
    int total = count + GetFishMardanGarayanNum();

    if (total < 0) {
        total = 0;
    }

    if (total > 10000) {
        total = 10000;
    }

    SaveData->SetGameIntFlag(0x14, total);
    std::println("now mardan num(IntFlag):\t{}", GetFishMardanGarayanNum());
}

int GetFishMardanGarayanNum() {
    return SaveData->GetGameIntFlag(0x14);
}

void ClearFishMardanGarayanNum() {
    SaveData->SetGameIntFlag(0x14, 0);
}

namespace {

/**
 * Reports whether the Mardan Garayan weapon has been handed over: zero once game flag 0xCA
 * marks it taken, one or two otherwise according to the Mardan Garayan flag.
 */
int AlreadyGetMardanWeapon() {
    int flag = SaveData->GetGameFlag(0xCA);

    if (flag == 0) {
        if (GetMardanGareyanFlag() > 0) {
            return 1;
        }

        return 2;
    }

    if (flag == 1) {
        return 0;
    }

    return flag;
}

} // namespace

void InitFishingExchange(u_long128 *buffer, int *tex_block, int mode) {
    FishMenu.buffer = reinterpret_cast<u_long128 *>(EdMenuBuffer.base + EdMenuBuffer.used * 16);
    FishMenu.buffer = MenuCalcBufAlignment(FishMenu.buffer);
    FishMenu.tex_block = tex_block[0];
    FishMenu.tex_block2 = tex_block[1];
    FishMenu.mode = mode;
    StartReadBG();
    FishMenu.buffer = FishMenu.buffer + (LoadFileBGMenuData("fishmenu.pac", FishMenu.buffer) >> 4) + 1;
    FishMenu.buffer = MenuCalcBufAlignment(FishMenu.buffer);
    FishMenu.ready = 0;
    FishMenu.confirm = 1;
    g_exchange_list.Reset(0, 0);
    FishMenu.fade_mode = FISH_EXCHANGE_FADE_IN;
    FishMenu.fade_count = 0;
    FishMenu.point = SaveData->GetFishingPoint();

    if (FishMenu.point < 0) {
        SaveData->SetFishingPoint(0);
        FishMenu.point = SaveData->GetFishingPoint();
    }

    if (FishMenu.point > 9999) {
        FishMenu.point = 9999;
    }

    StayTex = TexManager.GetTexture("stayframe", -1);
    GamePad.SetAutoRepeat(PAD_DPAD, 0x1E, 5);
    GamePad.MenuModeOn(0x78);
}

namespace {

int FishMenuTextureLoad() {
    int done = 0;

    if (FishMenu.ready == 0) {
        if (ReadBGSync() == 0) {
            BG_READ_INFO *file = GetReadBGFile(0);
            auto          texture = std::make_unique<LOADTEXTURE_INFO2[]>(3); // The frame, the board and the list's end.
            texture[0] = {FishFrameImage, 0, 0};
            texture[1] = {nullptr, 0, 0};
            texture[0].block_no = FishMenu.tex_block;
            texture[1].block_no = FishMenu.tex_block;
            texture[1].name = reinterpret_cast<char *>(GetPackFile(reinterpret_cast<u_int *>(file->buffer), "fishing.img", nullptr));
            TexManager.DeleteTextureBlock(FishMenu.tex_block);
            TexManager.CleanUpTextureList();
            TexManager.LoadTextureBlockEX(-1, texture.get());
            WepIcon = TexManager.GetTexture("wepicon", -1);
            ItemIcon = TexManager.GetTexture("itemicon", -1);
            InitMenuMesSet(MENU_MES_SET_ALLMENU, reinterpret_cast<short *>(GetPackFile(reinterpret_cast<u_int *>(file->buffer), FishMessageFile, nullptr)));
            CommonMenuMes2.mes_made = -1;
            AtoraNameMes.Preset(MES_PRESET_SYSTEM);

            for (int i = 0; i < 5; i++) {
                AtoraNameMes.mes_no[i] = GetExchangeItemList(i)->item_no + 100;
            }

            AtoraNameMes.narrow_gaiji = true;
            AtoraNameMes.style = MES_EDGE_DOUBLE;
            AtoraNameMes.value_signed = false;
            AtoraNameMes.value_show = true;
            AtoraNameMes.mes_made = -1;
            AtoraNameMes.MakeMesWin(0xC8);
            AtoraNameMes.Step();
            FishMenu.ready = 1;
            CommonMenuMes3.value_signed = false;
            CommonMenuMes3.value_show = true;
            CommonMenuMes3.stay_frame = true;
            CommonMenuMes3.value = 0;
            int digits = GetNumberKeta(0);
            CommonMenuMes3.mes_made = -1;
            CommonMenuMes3.MakeMesWin(digits + 0xCD);
            g_exchange_list.SetHandY(static_cast<int>(ExchangePlace("row_hand").y));
            done = 1;
        }
    } else {
        done = 1;
    }

    return done;
}

} // namespace

int FishingExchangeKey() {
    int result = 0;

    ReadBG();

#ifdef PAL
    // Debug shortcut: adds a Mardan Garayan catch.
    if (DebugMode && GamePad.Down2(PAD_TRIANGLE)) {
        s32 &caught = SaveData->mardan_garayan_caught;

        caught++;
        SetFishMardanGarayanNum(1);
    }

#endif
    int mardan = AlreadyGetMardanWeapon();
    int party = SaveData->GetDngStatus()->party_size;

    if (party <= 0) {
        party = 1;
    }

    int last_prize = party + 0x19;

    if (mardan == 1) {
        last_prize++;
    }

    switch (FishMenu.fade_mode) {
        case FISH_EXCHANGE_FADE_IN:
            FishMenuTextureLoad();
            FishMenu.fade_count++;

            if (FishMenu.ready != 0 && FishMenu.fade_count > 32) {
                FishMenu.fade_mode = FISH_EXCHANGE_SELECT;
            }

            break;
        case FISH_EXCHANGE_FADE_OUT:
            FishMenu.fade_count++;

            if (FishMenu.fade_count > 32) {
                result = 1;
            }

            break;
        case FISH_EXCHANGE_SELECT: {
            ui::ListCursor &list = g_exchange_list;
            list.SetLast(last_prize);
            int cursor = list.Cursor();
            int top = list.Top();

            if (GamePad.Down(PAD_R2 | PAD_R1 | PAD_RIGHT) != 0) {
                list.PageDown();
            }

            if (GamePad.Down(PAD_L2 | PAD_L1 | PAD_LEFT) != 0) {
                list.PageUp();
            }

            if (GamePad.Down(PAD_UP) != 0) {
                list.Up();
            }

            if (GamePad.Down(PAD_DOWN) != 0) {
                list.Down();
            }

#ifdef PAL
            // Debug shortcut: raises or lowers the points to spend.
            if (DebugMode) {
                if (GamePad.On2(PAD_CROSS) && FishMenu.point < 9999) {
                    FishMenu.point++;
                }

                if (GamePad.On2(PAD_CIRCLE) && FishMenu.point > 0) {
                    FishMenu.point--;
                }
            }

#endif
            list.Clamp();

            if (cursor != list.Cursor()) {
                ComMenuSePlay(MENU_SOUND_CURSOR);
            }

            FISH_EXCHANGE_ITEM *prize = GetExchangeItemList(list.Cursor());

            if (mardan == 1 && list.Cursor() == last_prize) {
                prize = GetExchangeItemList(0x20);
            }

            if (prize != nullptr) {
                COM_ITEM_INFO *info = GetCommonItemInfo(prize->item_no);

                if (info != nullptr) {
                    int mes_no = info->msg + 500;

                    if (CommonMenuMes2.mes_made != mes_no) {
                        CommonMenuMes2.MakeMesWin(mes_no);
                    }
                }
            }

            if (GamePad.Down(PAD_CROSS) != 0) {
                auto *status = static_cast<CUserStatus *>(SaveData->GetDngStatus());
                int   full = 0;
                int   kind = WhatIsKindofItem(prize->item_no);
                int   count = 0;

                switch (kind) {
                    case BOARD_PAGE_ITEM: {
                        ITEM_PACK *pack = &status->item_pack;

                        for (int i = 0; i < 3; i++) {
                            count += pack->quick_item_qty[i];
                        }

                        for (int k = 0; k < pack->num; k++) {
                            if (pack->item[k] >= ITEM_DUNGEON_START) {
                                count++;
                            }
                        }

                        if (count >= pack->num) {
                            full = 1;
                        }

                        break;
                    }
                    case BOARD_PAGE_WEAPON: {
                        int          owner = WhoIsWeaponEquip(prize->item_no);
                        int          held = 0;
                        WEAPON_HAVE *weapons = status->chara_weapons[owner];

                        for (int i = 0; i < 10; i++) {
                            if (weapons[i].item_no >= ITEM_WEAPON_START) {
                                held++;
                            }
                        }

                        if (held >= 10) {
                            full = 1;
                        }

                        break;
                    }
                    case BOARD_PAGE_ATTACH: {
                        DNG_CONSUMABLE *attach = status->consumable_items;
                        int             held = 0;

                        for (; count < 40; count++) {
                            if (attach[count].id >= ITEM_ATTACH_START) {
                                held++;
                            }
                        }

                        if (held >= 40) {
                            full = 1;
                        }

                        break;
                    }
                }

                if (prize->price > FishMenu.point) {
                    FishMenu.fade_mode = FISH_EXCHANGE_REFUSE;
                    FishMenu.warning = 14;
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                } else if (full != 0) {
                    FishMenu.warning = kind;
                    FishMenu.fade_mode = FISH_EXCHANGE_REFUSE;
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                } else {
                    FishMenu.confirm = 1;
                    list.SetHandY(FishMenu.confirm * 0x24 + static_cast<int>(ExchangePlace("answer_hands/0/answer_hand").y));
                    FishMenu.fade_mode = FISH_EXCHANGE_CONFIRM;
                    ComMenuSePlay(MENU_SOUND_CONFIRM);
                }
            } else if (GamePad.Down(PAD_CIRCLE) != 0) {
                FishMenu.fade_mode = FISH_EXCHANGE_FADE_OUT;
                FishMenu.fade_count = 0;
                ComMenuSePlay(MENU_SOUND_REFUSE);
            }

            if (top != list.Top()) {
                FISH_EXCHANGE_ITEM *entry = GetExchangeItemList(list.Top());

                for (int i = 0; i < 5; i++) {
                    if (mardan == 1 && list.Cursor() == list.Top() + i && list.Cursor() == last_prize) {
                        entry = GetExchangeItemList(0x20);
                    }

                    if (entry == nullptr) {
                        printf("getinfo is NULL\n");
                    } else {
                        COM_ITEM_INFO *info = GetCommonItemInfo(entry->item_no);

                        if (info != nullptr) {
                            AtoraNameMes.mes_no[i] = info->msg + 100;
                            entry++;
                        }
                    }
                }

                AtoraNameMes.mes_made = -1;
                AtoraNameMes.MakeMesWin(0xC8);
            }

            break;
        }
        case FISH_EXCHANGE_CONFIRM: {
            if (GamePad.Down(PAD_UP | PAD_DOWN) != 0) {
                if (FishMenu.confirm != 0) {
                    FishMenu.confirm = 0;
                } else {
                    FishMenu.confirm = 1;
                }

                ComMenuSePlay(MENU_SOUND_CURSOR);
            }

            FISH_EXCHANGE_ITEM *prize = nullptr;

            if (GamePad.Down(PAD_CROSS) != 0) {
                int enough = 1;
                prize = GetExchangeItemList(g_exchange_list.Cursor());

                if (mardan == 1 && g_exchange_list.Cursor() == last_prize) {
                    prize = GetExchangeItemList(0x20);
                }

                if (prize == nullptr) {
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                    break;
                }

                int price = prize->price;

                if (FishMenu.point < price) {
                    enough = 0;
                }

                if (FishMenu.confirm == 0) {
                    if (enough != 0) {
                        ComMenuSePlay(SE_PURCHASE);
                        SaveData->GetDngStatus()->GetItem(prize->item_no, 0);
                        FishMenu.point -= price;

                        if (prize->item_no == ITEM_WEAPON_MARDAN_EINS) {
                            SetAlreadyGetMardanWeapon(1);
                            ClearFishMardanGarayanNum();
                            g_exchange_list.Set(g_exchange_list.Cursor() - 1, g_exchange_list.Top() - 1);
                        }

                        if (FishMenu.point < 0) {
                            FishMenu.point = 0;
                        }
                    } else {
                        ComMenuSePlay(MENU_SOUND_REFUSE);
                    }
                } else {
                    ComMenuSePlay(MENU_SOUND_REFUSE);
                }

                g_exchange_list.SetHandY((g_exchange_list.Cursor() - g_exchange_list.Top()) * kListRow + static_cast<int>(ExchangePlace("row_hand").y));
                FishMenu.fade_mode = FISH_EXCHANGE_SELECT;
            } else if (GamePad.Down(PAD_CIRCLE) != 0) {
                ComMenuSePlay(MENU_SOUND_REFUSE);
                FishMenu.fade_mode = FISH_EXCHANGE_SELECT;
            }

            prize = GetExchangeItemList(g_exchange_list.Cursor());

            if (mardan == 1 && g_exchange_list.Cursor() == last_prize) {
                prize = GetExchangeItemList(0x20);
            }

            if (prize != nullptr) {
                COM_ITEM_INFO *info = GetCommonItemInfo(prize->item_no);

                if (info != nullptr) {
                    int msg = info->msg;

                    if (CommonMenuMes1.mes_made != 0xCA || CommonMenuMes1.mes_no[0] != msg + 100 || CommonMenuMes1.values[0] != prize->price) {
                        CommonMenuMes1.mes_made = -1;
                        CommonMenuMes1.mes_no[0] = msg + 100;
                        CommonMenuMes1.values[0] = prize->price;
                        CommonMenuMes1.MakeMesWin(0xCA);
                    }
                }
            }

            break;
        }
        case FISH_EXCHANGE_REFUSE: {
            if (GamePad.Down(PAD_CIRCLE | PAD_CROSS) != 0) {
                FishMenu.fade_mode = FISH_EXCHANGE_SELECT;
                ComMenuSePlay(MENU_SOUND_REFUSE);
            }

            if (CommonMenuMes1.mes_made != FishMenu.warning + 0xCB) {
                CommonMenuMes1.MakeMesWin(FishMenu.warning + 0xCB);
            }

            break;
        }
    }

    CursorVibeCnt++;

    if (CursorVibeCnt >= 0x066FF300) {
        CursorVibeCnt = 0;
    }

    return result;
}

char FishFrameImage[] __attribute__((section(".rodata"))) = "#frame_image#640#" SCREEN_HEIGHT_STR "#4";

char FishMessageFile[] __attribute__((section(".rodata"))) = "fishmes.bin";

namespace {

// The fades of the fishing's two lists: the picture of the game behind them, and theirs.
struct ListFade {
    int behind = 0x40;
    int alpha = 0x80;
};

ListFade FishListFade(bool opening, bool closing, int count) {
    ListFade fade;

    if (opening) {
        fade = {0x80 - count * 2, count * 4};
    } else if (closing) {
        fade = {count * 2 + 0x40, 0x80 - count * 4};
    }

    return {std::clamp(fade.behind, 0x40, 0x80), std::clamp(fade.alpha, 0, 0x80)};
}

// What the two scenes share: the picture behind them, their fade, the list's bar (its thumb at y from its top at the top of the list), and the names.
void SetFishList(ui::node::ScreenValues &values, const ListFade &fade, bool ready, int thumb, float length) {
    values.Set("behind", ui::node::ScreenStep([behind = fade.behind](ui::node::Canvas &, const ui::node::Color &) { FrameImageDraw(behind, 0x80); }));
    values.Set("is_ready", ready);
    values.Set("alpha", static_cast<double>(MenuAlpha(fade.alpha)));
    values.Set("bar.position", ui::node::Vec2{324.0f, static_cast<float>(thumb)});
    values.Set("bar.middle", ui::node::Rect2{0.0f, 4.0f, 8.0f, static_cast<float>(static_cast<int>(length))});
    values.Set("bar.bottom", ui::node::Vec2{0.0f, static_cast<float>(static_cast<int>(4.0f + length))});
    values.Set("rows", 5.0);
    // The names stay the game's message until message windows are on the framework.
    values.Set("names", ui::node::ScreenStep([alpha = fade.alpha](ui::node::Canvas &, const ui::node::Color &) {
                   MenuTextureReload(CommonMenuMes2.tex_block);
                   AtoraNameMes.edge_alpha = alpha;
                   AtoraNameMes.Step();
                   AtoraNameMes.DrawMesWin();
               }));
}

// The hand at what it's on, its place and its height eased.
void SetListHand(ui::node::ScreenValues &values, ui::ListCursor &list, const ui::node::Rect2 &at, int down) {
    list.EaseHand(static_cast<int>(at.y) + down);
    g_list_hand.SnapTo(at.x, static_cast<float>(list.HandY()));
    SetCursorHand(values, "hand.", static_cast<int>(g_list_hand.X()), static_cast<int>(g_list_hand.Y()), 1, 0x40);
}

// The values of the exchange (game:fish_exchange): its prizes and their prices, its help, the points left, and the trade's question.
void SetFishExchange(ui::node::ScreenValues &values, const ListFade &fade) {
    const ui::ListCursor &list = g_exchange_list;
    const int             alpha = fade.alpha;
    const int             mardan = AlreadyGetMardanWeapon();
    const int             last_prize = std::max<int>(SaveData->GetDngStatus()->party_size, 1) + 0x19 + (mardan == 1 ? 1 : 0);
    const float           rows = last_prize;
    const ui::node::Rect2 board = ExchangePlace("list");
    const ui::node::Rect2 name = ExchangePlace("names_place");

    SetFishList(values, fade, true, static_cast<int>(40.0f + list.Top() * (126.0f / rows)), 630.0f / rows - 8.0f);

    for (int i = 0; i < 5; i++) {
        const std::string   row = std::format("rows.{}.", i);
        const int           down = i * kListRow;
        FISH_EXCHANGE_ITEM *prize = GetExchangeItemList(list.Top() + i);

        if (mardan == 1 && i == 4 && list.Top() + 4 == last_prize) {
            prize = GetExchangeItemList(0x20);
        }

        const int top = static_cast<int>(board.y);
        values.Set(row + "has_icon", SetItemIcon(values, row + "icon.", prize->item_no, top + 0x14 + down, top, top + 0xCE, 0x80, 0));
        // The icon fades with the list; its shadow as the game rounds one fading by itself.
        values.Set(row + "icon.shadow_alpha", alpha > 0 ? static_cast<double>(MenuAlpha(alpha * 0x50 >> 7) / MenuAlpha(alpha)) : 0.0);
        values.Set(row + "price", static_cast<double>(prize->price));
        AtoraNameMes.line_pos[i].x = static_cast<int>(name.x);
        AtoraNameMes.line_pos[i].y = static_cast<int>(name.y) + down;
    }

    // The hand beside the prize, or beside the plates while the trade is asked.
    const bool asking = FishMenu.fade_mode == FISH_EXCHANGE_CONFIRM;
    const bool asked = asking || FishMenu.fade_mode == FISH_EXCHANGE_REFUSE;
    if (asking) {
        SetListHand(values, g_exchange_list, ExchangePlace(std::format("answer_hands/{}/answer_hand", FishMenu.confirm)), 0);
    } else {
        SetListHand(values, g_exchange_list, ExchangePlace("row_hand"), (list.Cursor() - list.Top()) * kListRow);
    }
    values.Set("has_hand", FishMenu.fade_mode != FISH_EXCHANGE_REFUSE);

    float win_x = 0.0f;
    float win_y = 0.0f;
    float win_w = 0.0f;
    float win_h = 0.0f;
    GetMainMenuRightHelpWinLangOffset(win_x, win_y, win_w, win_h);
    SetMenuHelp(values, "help.", ExchangePlace("help/message"), win_x, win_y, win_w, win_h);
    values.Set("help_text", ui::node::ScreenStep([alpha](ui::node::Canvas &, const ui::node::Color &) {
                   MenuTextureReload(CommonMenuMes2.tex_block);
                   CommonMenuMes2.edge_alpha = alpha;
                   CommonMenuMes2.Step();
                   CommonMenuMes2.DrawMesWin();
               }));
    values.Set("points", ui::node::ScreenStep([alpha, at = ExchangePlace("points")](ui::node::Canvas &, const ui::node::Color &) {
                   const int point = FishMenu.point;

                   if (CommonMenuMes3.value != point) {
                       CommonMenuMes3.value = point;
                       CommonMenuMes3.mes_made = -1;
                       CommonMenuMes3.MakeMesWin(GetNumberKeta(point) + 0xCD);
                   }

                   CommonMenuMes3.edge_alpha = alpha;
                   CommonMenuMes3.text_x = static_cast<int>(at.x);
                   CommonMenuMes3.text_y = static_cast<int>(at.y);
                   CommonMenuMes3.Step();
                   CommonMenuMes3.DrawMesWin();
               }));

    values.Set("is_asked", asked);
    values.Set("is_asking", asking);
    values.Set("dark", ui::node::ScreenStep([](ui::node::Canvas &, const ui::node::Color &) { AllFadeForMenu(0x40); }));
    values.Set("question", ui::node::ScreenStep([at = ExchangePlace("question")](ui::node::Canvas &, const ui::node::Color &) {
                   CommonMenuMes1.auto_pos = MES_POS_CENTRE;
                   MenuTextureReload(CommonMenuMes1.tex_block);
                   CommonMenuMes1.stay_frame = true;
                   CommonMenuMes1.text_x = static_cast<int>(at.x);
                   CommonMenuMes1.text_y = static_cast<int>(at.y);
                   CommonMenuMes1.Step();
                   CommonMenuMes1.DrawMesWin();
               }));
}

} // namespace

void FishingExchangeDraw() {
    ui::node::ScreenValues &values = ExchangeScreen().Values();
    const ListFade          fade = FishListFade(FishMenu.fade_mode == FISH_EXCHANGE_FADE_IN, FishMenu.fade_mode == FISH_EXCHANGE_FADE_OUT, FishMenu.fade_count);
    const bool              ready = FishMenu.ready != 0;

    setbilinear(0);
    if (ready) {
        SetFishExchange(values, fade);
    } else {
        SetFishList(values, fade, false, 0, 0.0f);
        values.Set("is_asked", false);
        values.Set("is_asking", false);
        values.Set("has_hand", false);
    }
    DrawGameScreen(ExchangeScreen());
    if (ready) {
        setbilinear(1);
    }
}

void ExitFishingExchange() {
    CommonMenuMes1.auto_pos = MES_POS_NONE;
    SaveData->SetFishingPoint(FishMenu.point);
    TexManager.DeleteTextureBlock(FishMenu.tex_block);
    TexManager.CleanUpTextureList();
    GamePad.AutoRepeatOff();
    GamePad.MenuModeOff();
}

int FishingExchangeLoop() {
    int done;

    done = FishingExchangeKey();
    FishingExchangeDraw();
    g_exchange_active = done == 0;

    if (done) {
        ExitFishingExchange();
        return 1;
    }

    return 0;
}

bool FishingListPointerUpdate() {
    const bool exchange = std::exchange(g_exchange_active, false);
    const bool record = std::exchange(g_record_active, false);
    if (!exchange && !record) {
        return !g_list_pointer.Close();
    }
    if (!g_list_pointer.IsOpen()) {
        g_list_pointer.Open();
    }
    const ui::MenuPointerTake take = g_list_pointer.Take(g_list_hand.X(), g_list_hand.Y());
    ui::MenuPointerShow(&g_list_pointer);
    const float x = g_list_pointer.x;
    const float y = g_list_pointer.y;

    // A refusal goes with any click; the trade's question takes its plates, the hand's row with them.
    if (exchange && FishMenu.fade_mode == FISH_EXCHANGE_REFUSE) {
        if ((take.clicked & 3) != 0) {
            ui::MenuPointerPress(kInputCircle);
        }
        return true;
    }
    if (exchange && FishMenu.fade_mode == FISH_EXCHANGE_CONFIRM) {
        for (int plate = 0; plate < 2 && take.pointing; plate++) {
            if (WholeRect(ExchangePlace(std::format("answer_areas/{}/answer_area", plate))).Contains(x, y)) {
                if (take.moved && FishMenu.confirm != plate) {
                    FishMenu.confirm = static_cast<s16>(plate);
                    ComMenuSePlay(MENU_SOUND_CURSOR);
                }
                if ((take.clicked & 1) != 0) {
                    ui::MenuPointerPress(kInputCross);
                }
            }
        }
        if ((take.clicked & 2) != 0) {
            ui::MenuPointerPress(kInputCircle);
        }
        return true;
    }
    if ((exchange && FishMenu.fade_mode != FISH_EXCHANGE_SELECT) || (record && FishRecordMenu.fade_mode != FISH_RECORD_VIEW)) {
        return true;
    }
    if ((take.clicked & 2) != 0) {
        ui::MenuPointerPress(kInputCircle);
        return true;
    }

    // A hover puts the cursor on the row; the left button trades for it; the wheel moves a row.
    ui::ListCursor &list = exchange ? g_exchange_list : g_record_list;
    list.SetFirstRow(WholeRect(exchange ? ExchangePlace("row_area") : RecordsPlace("row_area")));
    const int       hit = take.pointing ? list.Hit(x, y) : -1;
    if (hit >= 0 && take.moved && take.wheel == 0.0f) {
        list.Set(hit, list.Top());
        if (exchange && (take.clicked & 1) != 0) {
            ui::MenuPointerPress(kInputCross);
        }
    }
    if (take.pointing && take.wheel != 0.0f) {
        ui::MenuPointerPress(take.wheel > 0.0f ? kInputUp : kInputDown);
    }
    return true;
}

s8 FishMsg[18] = {10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 0, 1, 2, 3, 4, 5, 6, 7};

// FishMsg is the compiled species' names (fishing/host.cpp); the species answer.
int GetFishMsgNo(int fish_no) {
    return fishing::NameMessage(fish_no);
}

SV_FISH_DATA *GetFishingRankData(int rank_index) {
    return SaveData->GetFishingRank(rank_index);
}

void InitFishRecordView(u_long128 *buffer, int *tex_block, int mode) {
    u_long128 *load_buffer = buffer;

    if (buffer == nullptr) {
        load_buffer = reinterpret_cast<u_long128 *>(EdMenuBuffer.base + EdMenuBuffer.used * 16);
    }

    load_buffer = MenuCalcBufAlignment(load_buffer);
    FishRecordMenu.tex_block = tex_block[0];
    FishRecordMenu.tex_block2 = tex_block[1];
    FishRecordMenu.mode = mode;
    StartReadBG();
    LoadFileBGMenuData("fishrec.pak", load_buffer);
    FishRecordMenu.ready = 0;
    g_record_list.Reset(0x13, 0);
    FishRecordMenu.fade_count = 0;
    FishRecordMenu.fade_mode = FISH_RECORD_FADE_IN;
    StayTex = TexManager.GetTexture("stayframe", -1);
    GamePad.SetAutoRepeat(PAD_DPAD, 0x1E, 5);
    GamePad.MenuModeOn(0x78);
}

namespace {

/**
 * Leaves the fishing record view and releases its texture block.
 */
void ExitFishRecord() {
    TexManager.DeleteTextureBlock(FishRecordMenu.tex_block);
    TexManager.CleanUpTextureList();
    GamePad.AutoRepeatOff();
    GamePad.MenuModeOff();
}

} // namespace

void FishRecordTextureEnter() {
    if (ReadBGSync() != 0) {
        return;
    }

    BG_READ_INFO     *file = GetReadBGFile(0);
    LOADTEXTURE_INFO2 texture[3] = {
        {FishFrameImage, 0, 0},
        {nullptr,        0, 0},
        {nullptr,        0, 0},
    };
    texture[0].block_no = FishRecordMenu.tex_block;
    texture[1].block_no = FishRecordMenu.tex_block;
    texture[1].name = reinterpret_cast<char *>(GetPackFile(reinterpret_cast<u_int *>(file->buffer), "fishrec.img", nullptr));
    TexManager.DeleteTextureBlock(FishRecordMenu.tex_block);
    TexManager.CleanUpTextureList();
    TexManager.LoadTextureBlockEX(-1, texture);
    InitMenuMesSet(MENU_MES_SET_ALLMENU, reinterpret_cast<short *>(GetPackFile(reinterpret_cast<u_int *>(file->buffer), FishMessageFile, nullptr)));
    CommonMenuMes2.mes_made = -1;
    AtoraNameMes.mes_made = -1;

    for (int i = 0; i < 5; i++) {
        SV_FISH_DATA *rank = GetFishingRankData(g_record_list.Top() + i);

        if (rank != nullptr) {
            AtoraNameMes.mes_no[i] = GetFishMsgNo(rank->fish_id);
        } else {
            AtoraNameMes.mes_no[i] = 0;
        }
    }

    AtoraNameMes.MakeMesWin(0xC8);
    g_record_list.SetHandY(static_cast<int>(RecordsPlace("row_hand").y));
    FishRecordMenu.ready = 1;
}

namespace {

/**
 * Handles one frame of fishing record input and returns the mode it leaves the view in.
 */
int FishRecordViewKey() {
    ReadBG();
    int ret = 0;

    switch (FishRecordMenu.fade_mode) {
        case FISH_RECORD_FADE_IN:
            FishRecordMenu.fade_count++;

            if (!FishRecordMenu.ready) {
                FishRecordTextureEnter();
            } else if (FishRecordMenu.fade_count > 0x20) {
                FishRecordMenu.fade_mode = FISH_RECORD_VIEW;
                FishRecordMenu.fade_count = 0;
            }

            break;
        case FISH_RECORD_FADE_OUT:
            FishRecordMenu.fade_count++;

            if (FishRecordMenu.fade_count > 0x20) {
                ExitFishRecord();
                ret = 1;
            }

            break;
        case FISH_RECORD_VIEW: {
            ui::ListCursor &list = g_record_list;
            int             old_cursor = list.Cursor();

            if (GamePad.Down(PAD_R2 | PAD_R1 | PAD_RIGHT)) {
                list.PageDown();
            }

            if (GamePad.Down(PAD_L2 | PAD_L1 | PAD_LEFT)) {
                list.PageUp();
            }

            if (GamePad.Down(PAD_UP)) {
                list.Up();
            }

            if (GamePad.Down(PAD_DOWN)) {
                list.Down();
            }

            if (GamePad.Down(PAD_CIRCLE)) {
                FishRecordMenu.fade_mode = FISH_RECORD_FADE_OUT;
                FishRecordMenu.fade_count = 0;
            }

            // Debug shortcut: records a random catch.
            if (DebugMode && GamePad.Down2(PAD_CROSS)) {
                int fish_id = rand() % 18;
                SaveData->SetFishingRank(fish_id, rand() % 20);
            }

            if (old_cursor != list.Cursor()) {
                ComMenuSePlay(MENU_SOUND_CURSOR);

                for (int i = 0; i < 5; i++) {
                    SV_FISH_DATA *fish = GetFishingRankData(list.Top() + i);

                    if (fish != nullptr) {
                        AtoraNameMes.mes_no[i] = GetFishMsgNo(fish->fish_id);
                    } else {
                        AtoraNameMes.mes_no[i] = 0;
                    }
                }

                AtoraNameMes.mes_made = -1;
                AtoraNameMes.MakeMesWin(0xC8);
            }

            break;
        }
    }

    return ret;
}

// The values of the records (game:fish_records): each rank in view, its medal, and its fish's size.
void SetFishRecords(ui::node::ScreenValues &values, const ListFade &fade) {
    const ui::ListCursor &list = g_record_list;
    const ui::node::Rect2 name = RecordsPlace("names_place");

    SetFishList(values, fade, true, static_cast<int>(42.0f + 6.3f * list.Top()), 23.5f);

    for (int i = 0; i < 5; i++) {
        const std::string   row = std::format("rows.{}.", i);
        const int           rank_no = list.Top() + i;
        const SV_FISH_DATA *record = GetFishingRankData(rank_no);
        const bool          chosen = rank_no == list.Cursor();
        const int           size = record != nullptr ? static_cast<int>(record->rank) : 0;

        values.Set(row + "chosen", chosen ? 1.0 : 0.0);
        // The first rank's medal is gold; the cursor's rank shows its own.
        values.Set(row + "medal", rank_no == 0 ? 0.0 : chosen ? 2.0 : 1.0);
        values.Set(row + "rank", static_cast<double>(rank_no + 1));
        // Two digits stand about the medal's middle.
        values.Set(row + "rank_shift", ui::node::Vec2{GetNumberKeta(rank_no + 1) >= 2 ? 7.0f : 0.0f, 0.0f});
        values.Set(row + "has_size", size > 0);
        values.Set(row + "size", static_cast<double>(size));

        if (size > 0) {
            AtoraNameMes.line_pos[i].x = static_cast<int>(name.x);
            AtoraNameMes.line_pos[i].y = static_cast<int>(name.y) + i * kListRow;
        }
    }

    values.Set("has_garayan", GetMardanGareyanFlag() != 0);
    SetListHand(values, g_record_list, RecordsPlace("row_hand"), (list.Cursor() - list.Top()) * kListRow);
}

/**
 * Draws one frame of the fishing record view.
 */
void FishRecordViewDraw() {
    ui::node::ScreenValues &values = RecordsScreen().Values();
    const ListFade          fade = FishListFade(FishRecordMenu.fade_mode == FISH_RECORD_FADE_IN, FishRecordMenu.fade_mode == FISH_RECORD_FADE_OUT, FishRecordMenu.fade_count);
    const bool              ready = FishRecordMenu.ready != 0;

    setbilinear(0);
    if (ready) {
        SetFishRecords(values, fade);
    } else {
        SetFishList(values, fade, false, 0, 0.0f);
    }
    DrawGameScreen(RecordsScreen());
    if (ready) {
        setbilinear(1);
    }
}

} // namespace

int FishRecordViewLoop() {
    int done;

    done = FishRecordViewKey();
    FishRecordViewDraw();
    g_record_active = done == 0;
    return done;
}

} // namespace dc::game
