// Retail's trees (game/menu_tree.hpp) drawn on a canvas a control sets while it draws the game's text, with a canvas that records.

#include <gtest/gtest.h>

#include <span>
#include <string>
#include <vector>

#include "menu_tree.hpp"
#include "texture.hpp"

namespace dc::test {

namespace {

using namespace dc::ui::node;

// A canvas that records each picture's kind and rectangle.
class RecordingCanvas final : public Canvas {
public:
    void DrawRect(const Rect2 &rect, const Color &) override { ops.push_back({"rect", rect}); }
    void DrawRectShaded(const Rect2 &rect, const Corners &) override { ops.push_back({"rect_shaded", rect}); }
    void DrawRectBox(const Rect2 &rect, const Color &) override { ops.push_back({"rect_box", rect}); }
    void DrawTexture(const TextureRef &, const Rect2 &dest, const Rect2 &, const Color &) override { ops.push_back({"texture", dest}); }
    void DrawTextureAs(const TextureRef &, const Rect2 &dest, const Rect2 &, const Color &, SpriteCall) override { ops.push_back({"texture_as", dest}); }
    void DrawTextureShaded(const TextureRef &, const Rect2 &dest, const Rect2 &, const Corners &) override { ops.push_back({"shaded", dest}); }
    void DrawTextureTurned(const TextureRef &, const Rect2 &dest, const Rect2 &, const Color &, const Turn &) override {
        ops.push_back({"turned", dest});
    }
    void DrawQuads(const TextureRef &, std::span<const QuadVertex>) override { ops.push_back({"quads", {}}); }
    void PushClip(const Rect2 &) override {}
    void PopClip() override {}

    struct Op {
        std::string kind;
        Rect2       rect;
    };
    std::vector<Op> ops;
};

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

} // namespace dc::test
