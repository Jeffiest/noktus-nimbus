// Retail's trees (game/menu_tree.hpp) drawn on a canvas a control sets while it draws the game's text, with a canvas that records.

#include <gtest/gtest.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "battlemenu.hpp"
#include "itemdata.hpp"
#include "mainselect.hpp"
#include "memcard.hpp"
#include "menu_draw.hpp"
#include "menu_inventory.hpp"
#include "menu_tree.hpp"
#include "savedata.hpp"
#include "item/host.hpp"
#include "texture.hpp"
#include "userstatus.hpp"
#include "ui/node/scene_document.hpp"

namespace dc::game {
extern PERSONAL_BOARD *PerBoardPt; // menu_draw.cpp
}

namespace dc::test {

namespace {

using namespace dc::ui::node;

// A canvas that records each picture's kind and rectangle.
class RecordingCanvas final : public Canvas {
public:
    void DrawRect(const Rect2 &rect, const Color &) override { ops.push_back({"rect", rect}); }
    void DrawRectShaded(const Rect2 &rect, const Corners &) override { ops.push_back({"rect_shaded", rect}); }
    void DrawRectBox(const Rect2 &rect, const Color &) override { ops.push_back({"rect_box", rect}); }
    void DrawTexture(const TextureRef &texture, const Rect2 &dest, const Rect2 &source, const Color &color) override {
        ops.push_back({"texture", dest, source, color, texture.id});
    }
    void DrawTextureAs(const TextureRef &texture, const Rect2 &dest, const Rect2 &source, const Color &color, SpriteCall call) override {
        ops.push_back({call == SpriteCall::Plain ? "plain" : "coloured", dest, source, color, texture.id});
    }
    void DrawTextureShaded(const TextureRef &texture, const Rect2 &dest, const Rect2 &source, const Corners &colours) override {
        ops.push_back({"shaded", dest, source, colours.top_left, texture.id, colours.bottom_right});
    }
    void DrawTextureTurned(const TextureRef &, const Rect2 &dest, const Rect2 &, const Color &, const Turn &) override {
        ops.push_back({"turned", dest});
    }
    void DrawQuads(const TextureRef &, std::span<const QuadVertex>) override { ops.push_back({"quads", {}}); }
    void PushClip(const Rect2 &) override {}
    void PopClip() override {}

    struct Op {
        std::string kind;
        Rect2       rect;
        Rect2       source{};
        Color       color{};
        std::uint64_t picture = 0;
        Color       right{};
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
        game::DrawMenuTree([](Control &parent) { game::AddMenuAttachNumber(parent, 40, 50, 0, 0x280, game::ITEM_ATTACH_ATTACK, 3, 0x41, 0); });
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
            game::ActiveItemDraw(0x3A, 0x4A, 0x80);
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
        game::ActiveItemDraw(0x3A, 0x4A, 0x41);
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
                game::DrawPerBoardDraw(mark, 0, 360, y, kTop, kBottom, &sheet, 0x41);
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

// The board's marks as shipped, drawn by CommonIconDraw over a weapon equipped and the empty cells the active items take up, scrolled
// through every height about the board, against retail's own functions with only their draws swapped.
TEST(MenuTree, TheShippedBoardMarksDrawWhatRetailDrew) {
    for (const char *name : {"game.item_mark.json", "game.item_icon.json", "game.mark_equipped.json", "game.mark_reserved.json"}) {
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
                game::CommonIconDraw(page, 30, 362, y, kTop, kBottom, 0x41);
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
