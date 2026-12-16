// The UI's control tree (ui/node): layout, containers, themes, signals, focus and input, with a canvas that records and a font of fixed
// widths, so nothing here needs the game or a renderer.

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "ui/node/containers.hpp"
#include "ui/node/game_font.hpp"
#include "ui/node/root.hpp"
#include "ui/node/retail.hpp"
#include "ui/node/widgets.hpp"

namespace {

using namespace dc::ui::node;

// A canvas that records what's drawn: each fill and picture as its rectangle and colour, the clips as they're pushed.
class RecordingCanvas final : public Canvas {
public:
    struct Op {
        std::string kind;
        Rect2       rect;
        Color       color;
        std::string text{};
        Rect2       source{};
        Diagonal    diagonal = Diagonal::Rising;
    };

    void DrawRect(const Rect2 &rect, const Color &color) override { ops.push_back({"rect", rect, color}); }
    void DrawRectShaded(const Rect2 &rect, const Corners &colours) override { ops.push_back({"rect_shaded", rect, colours.top_left}); }
    void DrawRectBox(const Rect2 &rect, const Color &color) override { ops.push_back({"rect_box", rect, color}); }
    void DrawTextureTurned(const TextureRef &, const Rect2 &dest, const Rect2 &, const Color &color, const Turn &) override {
        ops.push_back({"turned", dest, color});
    }
    void DrawTexture(const TextureRef &, const Rect2 &dest, const Rect2 &source, const Color &color) override {
        ops.push_back({"texture", dest, color, {}, source});
    }
    void DrawTextureAs(const TextureRef &, const Rect2 &dest, const Rect2 &source, const Color &color, SpriteCall call) override {
        ops.push_back({call == SpriteCall::Plain ? "plain" : "coloured", dest, color, {}, source});
    }
    void DrawTextureShaded(const TextureRef &, const Rect2 &dest, const Rect2 &, const Corners &colours) override {
        ops.push_back({"shaded", dest, colours.top_left, {}, {}, colours.diagonal});
        ops.push_back({"shaded_bottom", dest, colours.bottom_right});
    }
    void DrawQuads(const TextureRef &, std::span<const QuadVertex> vertices) override {
        for (const QuadVertex &corner : vertices) {
            ops.push_back({"quad_corner", {corner.position.x, corner.position.y, 0.0f, 0.0f}, corner.color, {}, {corner.uv.x, corner.uv.y, 0.0f, 0.0f}});
        }
    }
    void PushClip(const Rect2 &rect) override { ops.push_back({"clip", rect, {}}); }
    void PopClip() override { ops.push_back({"unclip", {}, {}}); }

    std::vector<Op> ops;
};

// A font whose letters are each 8 pixels wide at size 1 and whose lines are 10 apart; its lines draw as "text" ops at their left edge.
class FixedFont final : public Font {
public:
    class Line final : public TextLine {
    public:
        Line(std::string text, float size, const Lettering &lettering) : m_text(std::move(text)), m_size(size), m_lettering(lettering) {}
        float Width() const override { return 8.0f * m_size * static_cast<float>(m_text.size()); }
        void  Draw(Canvas &canvas, Vec2 at, HAlign align, const Color &modulate) const override {
            const float left = align == HAlign::Left ? at.x : align == HAlign::Center ? at.x - Width() * 0.5f : at.x - Width();
            static_cast<RecordingCanvas &>(canvas).ops.push_back(
                {"text", {left, at.y, Width(), 10.0f * m_size}, m_lettering.color * modulate, m_text});
        }

    private:
        std::string m_text;
        float       m_size;
        Lettering   m_lettering;
    };

    std::unique_ptr<TextLine> Shape(std::string_view text, float size, const Lettering &lettering) const override {
        shaped++;
        return std::make_unique<Line>(std::string(text), size, lettering);
    }
    float LineHeight(float size) const override { return 10.0f * size; }

    mutable int shaped = 0;
};

// A control of a fixed minimum size that fills itself with a colour, keeps the input it's given and takes what `takes` says.
class Box final : public Control {
public:
    explicit Box(Vec2 least = {}, Color fill = {}) : m_least(least), m_fill(fill) {}

    Vec2 MinimumSize() const override { return m_least; }
    bool GuiInput(const InputEvent &event) override {
        seen.push_back(event);
        return takes;
    }

    std::vector<InputEvent> seen;
    bool                    takes = false;

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override { canvas.DrawRect(GetRect(), m_fill * modulate); }

private:
    Vec2  m_least;
    Color m_fill;
};

TEST(UiNode, AnchorsAndOffsetsPlaceAControlInItsParent) {
    Root  root;
    Box  &full = root.Content().Add<Box>();
    full.SetAnchorsPreset(LayoutPreset::FullRect);
    full.offsets = {10.0f, 20.0f, -30.0f, -40.0f};
    Box &corner = full.Add<Box>(Vec2{50.0f, 20.0f});
    corner.SetAnchorsPreset(LayoutPreset::BottomRight);
    Box &middle = full.Add<Box>(Vec2{100.0f, 40.0f});
    middle.SetAnchorsPreset(LayoutPreset::Center);
    Box &placed = full.Add<Box>(Vec2{8.0f, 8.0f});
    placed.SetPlace({5.0f, 6.0f}, {2.0f, 2.0f});
    root.Layout();
    EXPECT_EQ(full.GetRect(), (Rect2{10.0f, 20.0f, 600.0f, 420.0f}));
    EXPECT_EQ(corner.GetRect(), (Rect2{560.0f, 420.0f, 50.0f, 20.0f})) << "at its parent's bottom right, its size kept";
    EXPECT_EQ(middle.GetRect(), (Rect2{260.0f, 210.0f, 100.0f, 40.0f})) << "centred";
    EXPECT_EQ(placed.GetRect(), (Rect2{15.0f, 26.0f, 8.0f, 8.0f})) << "grown to its minimum from its top left";
}

TEST(UiNode, ABoxSharesItsRoomByMinimumSizesAndStretch) {
    Root           root;
    VBoxContainer &column = root.Content().Add<VBoxContainer>();
    column.SetPlace({0.0f, 0.0f}, {200.0f, 300.0f});
    column.Overrides().SetConstant("VBoxContainer", "separation", 10.0f);
    Box &top = column.Add<Box>(Vec2{50.0f, 40.0f});
    Box &grows = column.Add<Box>(Vec2{60.0f, 20.0f});
    Box &grows_twice = column.Add<Box>(Vec2{70.0f, 20.0f});
    grows.size_flags_vertical = kSizeFill | kSizeExpand;
    grows_twice.size_flags_vertical = kSizeFill | kSizeExpand;
    grows_twice.stretch_ratio = 2.0f;
    top.size_flags_horizontal = kSizeShrinkCenter;
    EXPECT_EQ(column.CombinedMinimumSize(), (Vec2{70.0f, 100.0f}));
    root.Layout();
    // 300 less 80 of minimums and 20 of gaps leaves 200: a third to one, two thirds to the other.
    EXPECT_EQ(top.GetRect(), (Rect2{75.0f, 0.0f, 50.0f, 40.0f})) << "centred across, as its flags say";
    EXPECT_NEAR(grows.GetRect().y, 50.0f, 1e-4f);
    EXPECT_NEAR(grows.GetRect().h, 20.0f + 200.0f / 3.0f, 1e-3f);
    EXPECT_NEAR(grows_twice.GetRect().h, 20.0f + 400.0f / 3.0f, 1e-3f);
    EXPECT_NEAR(grows_twice.GetRect().Bottom(), 300.0f, 1e-3f) << "the column filled to its end";
    EXPECT_EQ(grows.GetRect().w, 200.0f) << "filling across";

    grows.size_flags_vertical = kSizeFill;
    grows_twice.size_flags_vertical = kSizeFill;
    column.alignment = BoxAlignment::End;
    root.Layout();
    EXPECT_EQ(top.GetRect().y, 200.0f) << "none expanding: at the end";
}

TEST(UiNode, MarginPanelCenterAndGridPlaceTheirChildren) {
    Root root;
    auto theme = std::make_shared<Theme>();
    theme->SetConstant("MarginContainer", "margin_left", 4.0f);
    theme->SetConstant("MarginContainer", "margin_top", 6.0f);
    theme->SetConstant("MarginContainer", "margin_right", 8.0f);
    theme->SetConstant("MarginContainer", "margin_bottom", 10.0f);
    auto panel_box = std::make_shared<StyleBoxFlat>();
    panel_box->content_margins = {12.0f, 12.0f, 12.0f, 12.0f};
    theme->SetStyleBox("PanelContainer", "panel", panel_box);
    theme->SetConstant("GridContainer", "h_separation", 2.0f);
    theme->SetConstant("GridContainer", "v_separation", 3.0f);
    root.Content().theme = theme;

    MarginContainer &margin = root.Content().Add<MarginContainer>();
    margin.SetPlace({0.0f, 0.0f}, {100.0f, 100.0f});
    Box &inside = margin.Add<Box>();
    PanelContainer &panel = root.Content().Add<PanelContainer>();
    panel.SetPlace({200.0f, 0.0f}, {10.0f, 10.0f});
    Box &content = panel.Add<Box>(Vec2{30.0f, 20.0f});
    CenterContainer &centre = root.Content().Add<CenterContainer>();
    centre.SetPlace({0.0f, 200.0f}, {100.0f, 100.0f});
    Box &small = centre.Add<Box>(Vec2{20.0f, 10.0f});
    GridContainer &grid = root.Content().Add<GridContainer>();
    grid.columns = 2;
    grid.SetPlace({300.0f, 300.0f}, {0.0f, 0.0f});
    std::vector<Box *> cells;
    for (int i = 0; i < 3; i++) {
        cells.push_back(&grid.Add<Box>(Vec2{10.0f + 10.0f * static_cast<float>(i), 5.0f}));
    }
    root.Layout();
    EXPECT_EQ(inside.GetRect(), (Rect2{4.0f, 6.0f, 88.0f, 84.0f}));
    EXPECT_EQ(panel.GetRect(), (Rect2{200.0f, 0.0f, 54.0f, 44.0f})) << "grown to its content and the surface's margins";
    EXPECT_EQ(content.GetRect(), (Rect2{212.0f, 12.0f, 30.0f, 20.0f}));
    EXPECT_EQ(small.GetRect(), (Rect2{40.0f, 245.0f, 20.0f, 10.0f}));
    EXPECT_EQ(grid.GetRect(), (Rect2{300.0f, 300.0f, 52.0f, 13.0f})) << "columns 30 and 20 wide, two rows";
    EXPECT_EQ(cells[1]->GetRect(), (Rect2{332.0f, 300.0f, 20.0f, 5.0f}));
    EXPECT_EQ(cells[2]->GetRect(), (Rect2{300.0f, 308.0f, 30.0f, 5.0f}));
}

TEST(UiNode, ALookComesFromOverridesThenThemesUpTheTreeThenTheDefault) {
    Root root;
    auto base = std::make_shared<Theme>();
    base->SetColor("Box", "font_color", Color{0.1f, 0.1f, 0.1f, 1.0f});
    base->SetColor("Control", "font_color", Color{0.2f, 0.2f, 0.2f, 1.0f});
    auto screen = std::make_shared<Theme>();
    screen->fallback = base;
    screen->SetColor("Title", "font_color", Color{0.3f, 0.3f, 0.3f, 1.0f});
    root.Content().theme = screen;
    Box &plain = root.Content().Add<Box>();
    EXPECT_EQ(plain.ThemeColor("font_color").r, 0.2f) << "the screen's theme falls back to its base for Control";
    plain.theme_type_variation = "Title";
    EXPECT_EQ(plain.ThemeColor("font_color").r, 0.3f) << "its variation first";
    plain.Overrides().SetColor("Title", "font_color", Color{0.4f, 0.4f, 0.4f, 1.0f});
    EXPECT_EQ(plain.ThemeColor("font_color").r, 0.4f) << "its own override over every theme";
    EXPECT_EQ(plain.ThemeColor("missing", Color{0.5f, 0.5f, 0.5f, 1.0f}).r, 0.5f) << "the fallback where nothing has it";
    EXPECT_EQ(plain.ThemeConstant("missing", 7.0f), 7.0f);
}

TEST(UiNode, ASignalCallsItsCallbacksInOrderAndLetsThemDisconnect) {
    Signal<int>      signal;
    std::vector<int> calls;
    int              second = 0;
    signal.Connect([&](int value) { calls.push_back(value); });
    second = signal.Connect([&](int value) {
        calls.push_back(value * 10);
        signal.Disconnect(second);
    });
    signal.Emit(1);
    signal.Emit(2);
    EXPECT_EQ(calls, (std::vector<int>{1, 10, 2})) << "the second gone after its first call";
    EXPECT_TRUE(signal.Connected());
}

TEST(UiNode, FocusMovesToTheNearestControlThatWayOrItsNamedNeighbour) {
    Root               root;
    std::vector<Box *> grid;
    for (int row = 0; row < 2; row++) {
        for (int col = 0; col < 3; col++) {
            Box &cell = root.Content().Add<Box>();
            cell.SetName("cell" + std::to_string(row * 3 + col));
            cell.SetPlace({100.0f * static_cast<float>(col), 50.0f * static_cast<float>(row)}, {80.0f, 40.0f});
            cell.focus_mode = FocusMode::All;
            grid.push_back(&cell);
        }
    }
    root.Layout();
    int entered = 0;
    grid[1]->focus_entered.Connect([&] { entered++; });
    grid[0]->GrabFocus();
    EXPECT_TRUE(root.Input(InputEvent::Press(Action::Right)));
    EXPECT_EQ(root.Focused(), grid[1]);
    EXPECT_EQ(entered, 1);
    root.Input(InputEvent::Press(Action::Down));
    EXPECT_EQ(root.Focused(), grid[4]);
    EXPECT_FALSE(root.Input(InputEvent::Press(Action::Down))) << "nothing further down";
    EXPECT_EQ(root.Focused(), grid[4]);
    grid[4]->focus_neighbors[static_cast<std::size_t>(Direction::Right)] = "../cell0";
    root.Input(InputEvent::Press(Action::Right));
    EXPECT_EQ(root.Focused(), grid[0]) << "its named neighbour over the nearest";
}

TEST(UiNode, AnActionGoesToTheFocusThenUpTheTreeThenUnhandled) {
    Root root;
    Box &parent = root.Content().Add<Box>();
    Box &child = parent.Add<Box>();
    child.focus_mode = FocusMode::All;
    root.Layout();
    child.GrabFocus();
    int unhandled = 0;
    root.unhandled_input.Connect([&](const InputEvent &) { unhandled++; });
    EXPECT_FALSE(root.Input(InputEvent::Press(Action::Cancel)));
    EXPECT_EQ(child.seen.size(), 1u);
    EXPECT_EQ(parent.seen.size(), 1u) << "passed up as the child didn't take it";
    EXPECT_EQ(unhandled, 1);
    parent.takes = true;
    EXPECT_TRUE(root.Input(InputEvent::Press(Action::Accept)));
    EXPECT_EQ(unhandled, 1);
}

TEST(UiNode, TheMouseFindsTheTopControlUnderItAndBubblesWhereItPasses) {
    Root root;
    Box &back = root.Content().Add<Box>();
    back.SetPlace({0.0f, 0.0f}, {100.0f, 100.0f});
    Box &front = back.Add<Box>();
    front.SetPlace({10.0f, 10.0f}, {20.0f, 20.0f});
    front.focus_mode = FocusMode::Click;
    Box &ghost = root.Content().Add<Box>();
    ghost.SetPlace({0.0f, 0.0f}, {100.0f, 100.0f});
    ghost.mouse_filter = MouseFilter::Ignore;
    root.Layout();
    EXPECT_EQ(root.ControlAt({15.0f, 15.0f}), &front) << "the ghost over it ignores the mouse";
    EXPECT_EQ(root.ControlAt({50.0f, 50.0f}), &back);
    EXPECT_EQ(root.ControlAt({500.0f, 50.0f}), nullptr);

    int entered = 0;
    int left = 0;
    front.mouse_entered.Connect([&] { entered++; });
    front.mouse_exited.Connect([&] { left++; });
    root.Input(InputEvent::Motion({15.0f, 15.0f}));
    root.Input(InputEvent::Motion({16.0f, 15.0f}));
    root.Input(InputEvent::Motion({50.0f, 50.0f}));
    EXPECT_EQ(entered, 1);
    EXPECT_EQ(left, 1);

    EXPECT_TRUE(root.Input(InputEvent::Click({15.0f, 15.0f})));
    EXPECT_EQ(root.Focused(), &front) << "a click gives focus where it's taken from the mouse";
    EXPECT_TRUE(back.seen.size() == 1) << "the front stops the mouse: the back saw only its own motion";
    front.mouse_filter = MouseFilter::Pass;
    root.Input(InputEvent::Click({15.0f, 15.0f}));
    EXPECT_EQ(back.seen.size(), 2u) << "passed through to the back";
}

TEST(UiNode, ATreeDrawsInOrderUnderItsModulateAndClips) {
    Root  root;
    Box  &panel = root.Content().Add<Box>(Vec2{}, Color{1.0f, 0.0f, 0.0f, 1.0f});
    panel.SetPlace({0.0f, 0.0f}, {100.0f, 100.0f});
    panel.modulate = {1.0f, 1.0f, 1.0f, 0.5f};
    panel.clip_contents = true;
    Box &first = panel.Add<Box>(Vec2{}, Color{0.0f, 1.0f, 0.0f, 1.0f});
    first.SetPlace({0.0f, 0.0f}, {10.0f, 10.0f});
    Box &hidden = panel.Add<Box>();
    hidden.visible = false;
    Box &second = panel.Add<Box>(Vec2{}, Color{0.0f, 0.0f, 1.0f, 1.0f});
    second.SetPlace({5.0f, 5.0f}, {10.0f, 10.0f});
    second.self_modulate = {1.0f, 1.0f, 1.0f, 0.5f};
    root.Layout();
    RecordingCanvas canvas;
    root.Draw(canvas);
    ASSERT_EQ(canvas.ops.size(), 5u) << "the panel, a clip, two children (the hidden one not), the clip ended";
    EXPECT_EQ(canvas.ops[0].kind, "rect");
    EXPECT_EQ(canvas.ops[0].color, (Color{1.0f, 0.0f, 0.0f, 0.5f}));
    EXPECT_EQ(canvas.ops[1].kind, "clip");
    EXPECT_EQ(canvas.ops[2].color.g, 1.0f);
    EXPECT_EQ(canvas.ops[3].color, (Color{0.0f, 0.0f, 1.0f, 0.25f})) << "its parent's alpha and its own";
    EXPECT_EQ(canvas.ops[4].kind, "unclip");
}

TEST(UiNode, AControlLeavingTheTreeLetsGoOfFocusAndHover) {
    Root root;
    Box &parent = root.Content().Add<Box>();
    parent.SetPlace({0.0f, 0.0f}, {50.0f, 50.0f});
    Box &child = parent.Add<Box>();
    child.SetPlace({0.0f, 0.0f}, {50.0f, 50.0f});
    child.focus_mode = FocusMode::All;
    root.Layout();
    child.GrabFocus();
    root.Input(InputEvent::Motion({5.0f, 5.0f}));
    ASSERT_EQ(root.Hovered(), &child);
    std::unique_ptr<Control> removed = root.Content().RemoveChild(parent);
    EXPECT_EQ(root.Focused(), nullptr);
    EXPECT_EQ(root.Hovered(), nullptr);
    EXPECT_EQ(removed->GetRoot(), nullptr);
    EXPECT_EQ(root.Content().FindChild("anything"), nullptr);
}

} // namespace

namespace {

// A theme with the fixed font for every control, and a flat box for each named surface.
std::shared_ptr<Theme> WidgetTheme(const std::shared_ptr<FixedFont> &font) {
    auto theme = std::make_shared<Theme>();
    for (const char *type : {"Label", "Button", "ItemList"}) {
        theme->SetFont(type, "font", font);
    }
    auto normal = std::make_shared<StyleBoxFlat>();
    normal->content_margins = {4.0f, 2.0f, 4.0f, 2.0f};
    normal->background = {0.1f, 0.1f, 0.1f, 1.0f};
    theme->SetStyleBox("Button", "normal", normal);
    auto hover = std::make_shared<StyleBoxFlat>(*normal);
    hover->background = {0.2f, 0.2f, 0.2f, 1.0f};
    theme->SetStyleBox("Button", "hover", hover);
    theme->SetColor("Button", "font_color", {1.0f, 1.0f, 1.0f, 1.0f});
    theme->SetColor("Button", "font_hover_color", {1.0f, 1.0f, 0.0f, 1.0f});
    theme->SetSound("Button", "pressed", "decide");
    theme->SetSound("ItemList", "cursor", "move");
    theme->SetColor("ItemList", "font_selected_color", {0.0f, 1.0f, 0.0f, 1.0f});
    theme->SetConstant("ItemList", "row_height", 12.0f);
    auto selected = std::make_shared<StyleBoxFlat>();
    theme->SetStyleBox("ItemList", "selected", selected);
    return theme;
}

std::vector<RecordingCanvas::Op> TextOps(const RecordingCanvas &canvas) {
    std::vector<RecordingCanvas::Op> out;
    for (const RecordingCanvas::Op &op : canvas.ops) {
        if (op.kind == "text") {
            out.push_back(op);
        }
    }
    return out;
}

} // namespace

TEST(UiNode, ALabelSizesToItsTextPlacesItAndWrapsAtSpaces) {
    auto  font = std::make_shared<FixedFont>();
    Root  root;
    root.Content().theme = WidgetTheme(font);
    Label &label = root.Content().Add<Label>("ab cd");
    label.SetPlace({10.0f, 20.0f}, {100.0f, 30.0f});
    root.Layout();
    EXPECT_EQ(label.CombinedMinimumSize(), (Vec2{40.0f, 10.0f}));

    label.horizontal_alignment = HAlign::Center;
    label.vertical_alignment = VAlign::Center;
    RecordingCanvas canvas;
    root.Draw(canvas);
    std::vector<RecordingCanvas::Op> text = TextOps(canvas);
    ASSERT_EQ(text.size(), 1u);
    EXPECT_EQ(text[0].rect, (Rect2{40.0f, 30.0f, 40.0f, 10.0f})) << "the middle of 10..110 across, of 20..50 down";

    const int shaped = font->shaped;
    root.Draw(canvas);
    EXPECT_EQ(font->shaped, shaped) << "nothing changed, nothing reshaped";

    label.autowrap = true;
    label.SetText("ab cd efgh");
    label.SetPlace({0.0f, 0.0f}, {48.0f, 40.0f});
    label.horizontal_alignment = HAlign::Left;
    label.vertical_alignment = VAlign::Top;
    root.Layout();
    canvas.ops.clear();
    root.Draw(canvas);
    text = TextOps(canvas);
    ASSERT_EQ(text.size(), 2u) << "\"ab cd\" is 40 wide and fits 48; \"ab cd efgh\" doesn't";
    EXPECT_EQ(text[0].text, "ab cd");
    EXPECT_EQ(text[1].text, "efgh");
    EXPECT_EQ(text[1].rect.y, 10.0f);
}

TEST(UiNode, AButtonPressesByAcceptOrAClickReleasedOnItAndLooksByItsState) {
    auto   font = std::make_shared<FixedFont>();
    Root   root;
    root.Content().theme = WidgetTheme(font);
    std::vector<std::string> sounds;
    root.sound.Connect([&](std::string_view sound) { sounds.emplace_back(sound); });
    Button &button = root.Content().Add<Button>("Go");
    button.SetPlace({0.0f, 0.0f}, {10.0f, 10.0f});
    root.Layout();
    EXPECT_EQ(button.GetRect().w, 24.0f) << "16 of text and 4 of margin each side";
    EXPECT_EQ(button.GetRect().h, 14.0f);

    int presses = 0;
    button.pressed.Connect([&] { presses++; });
    button.GrabFocus();
    root.Input(InputEvent::Press(Action::Accept));
    EXPECT_EQ(presses, 1);
    EXPECT_EQ(sounds, std::vector<std::string>{"decide"});

    root.Input(InputEvent::Click({5.0f, 5.0f}));
    root.Input(InputEvent::Click({5.0f, 5.0f}, 1, false));
    EXPECT_EQ(presses, 2);
    root.Input(InputEvent::Click({5.0f, 5.0f}));
    root.Input(InputEvent::Click({100.0f, 100.0f}, 1, false));
    EXPECT_EQ(presses, 2) << "let go off it: not pressed";

    root.Input(InputEvent::Motion({5.0f, 5.0f}));
    RecordingCanvas canvas;
    root.Draw(canvas);
    ASSERT_FALSE(canvas.ops.empty());
    EXPECT_EQ(canvas.ops[0].color, (Color{0.2f, 0.2f, 0.2f, 1.0f})) << "the hover surface";
    EXPECT_EQ(TextOps(canvas).at(0).color, (Color{1.0f, 1.0f, 0.0f, 1.0f})) << "the hover colour";

    button.disabled = true;
    root.Input(InputEvent::Press(Action::Accept));
    EXPECT_EQ(presses, 2);

    button.disabled = false;
    button.toggle_mode = true;
    bool state = false;
    button.toggled.Connect([&](bool on) { state = on; });
    button.Press();
    EXPECT_TRUE(state);
    EXPECT_TRUE(button.button_pressed);
}

TEST(UiNode, AnItemListMovesItsChoiceScrollsToItAndPicksIt) {
    auto      font = std::make_shared<FixedFont>();
    Root      root;
    root.Content().theme = WidgetTheme(font);
    std::vector<std::string> sounds;
    root.sound.Connect([&](std::string_view sound) { sounds.emplace_back(sound); });
    ItemList &list = root.Content().Add<ItemList>();
    for (const char *name : {"one", "two", "three", "four", "five"}) {
        list.AddItem(name);
    }
    list.GetItem(4).disabled = true;
    list.SetPlace({0.0f, 0.0f}, {100.0f, 36.0f});
    root.Layout();
    EXPECT_EQ(list.VisibleRows(), 3);

    std::vector<int> selected;
    std::vector<int> activated;
    list.item_selected.Connect([&](int index) { selected.push_back(index); });
    list.item_activated.Connect([&](int index) { activated.push_back(index); });
    list.GrabFocus();
    root.Input(InputEvent::Press(Action::Down));
    EXPECT_EQ(list.Selected(), 0) << "the first press chooses the first row";
    for (int i = 0; i < 3; i++) {
        root.Input(InputEvent::Press(Action::Down));
    }
    EXPECT_EQ(list.Selected(), 3);
    EXPECT_EQ(list.FirstVisible(), 1) << "scrolled to keep row 3 in view";
    EXPECT_EQ(selected, (std::vector<int>{0, 1, 2, 3}));
    EXPECT_EQ(sounds.size(), 4u);

    root.Input(InputEvent::Press(Action::Accept));
    EXPECT_EQ(activated, std::vector<int>{3});

    RecordingCanvas canvas;
    root.Draw(canvas);
    std::vector<RecordingCanvas::Op> text = TextOps(canvas);
    ASSERT_EQ(text.size(), 3u);
    EXPECT_EQ(text[0].text, "two");
    EXPECT_EQ(text[2].text, "four");
    EXPECT_EQ(text[2].color, (Color{0.0f, 1.0f, 0.0f, 1.0f})) << "the chosen row's colour";

    root.Input(InputEvent::Press(Action::Down));
    root.Input(InputEvent::Press(Action::Accept));
    EXPECT_EQ(activated, std::vector<int>{3}) << "a disabled row isn't picked";
    EXPECT_FALSE(root.Input(InputEvent::Press(Action::Down))) << "past the end the list lets the press go (to move focus on)";

    root.Input(InputEvent::Click({10.0f, 2.0f}));
    EXPECT_EQ(list.Selected(), 2) << "the top row shown is row 2";
    EXPECT_EQ(activated, (std::vector<int>{3, 2}));
}

TEST(UiNode, AScrollContainerScrollsByTheWheelAndToTheFocus) {
    Root             root;
    ScrollContainer &scroll = root.Content().Add<ScrollContainer>();
    scroll.SetPlace({0.0f, 0.0f}, {100.0f, 50.0f});
    VBoxContainer &column = scroll.Add<VBoxContainer>();
    std::vector<Box *> rows;
    for (int i = 0; i < 6; i++) {
        Box &row = column.Add<Box>(Vec2{10.0f, 20.0f});
        row.focus_mode = FocusMode::All;
        rows.push_back(&row);
    }
    root.Layout();
    EXPECT_EQ(scroll.MaxScroll(), 6 * 20.0f + 5 * 4.0f - 50.0f);
    EXPECT_EQ(column.GetRect().w, 94.0f) << "room left for the bar";

    root.Input({.kind = InputEvent::Kind::MouseWheel, .position = {10.0f, 10.0f}, .wheel = -1.0f});
    EXPECT_EQ(scroll.scroll, 24.0f) << "the wheel reaches the container past the row under it";
    EXPECT_EQ(rows[0]->GetRect().y, -24.0f);

    rows[5]->GrabFocus();
    root.Layout();
    root.Layout();
    EXPECT_EQ(scroll.scroll, scroll.MaxScroll()) << "scrolled down to the focused last row";
    EXPECT_EQ(rows[5]->GetRect().Bottom(), 50.0f);
}

TEST(UiNode, AControlFreedFromItsOwnSignalOrProcessIsFreedAfterTheRootIsDone) {
    auto  font = std::make_shared<FixedFont>();
    Root  root;
    root.Content().theme = WidgetTheme(font);
    VBoxContainer &menu = root.Content().Add<VBoxContainer>();
    menu.SetPlace({0.0f, 0.0f}, {100.0f, 100.0f});
    Button &close = menu.Add<Button>("Close");
    ItemList &list = menu.Add<ItemList>();
    list.AddItem("one");
    root.Layout();

    // A click on the button frees the menu from its pressed signal; the release then reaches nothing freed.
    bool freed_in_signal = false;
    close.pressed.Connect([&] {
        menu.QueueFree();
        freed_in_signal = menu.IsQueuedForDeletion();
    });
    const Vec2 on = close.GetRect().Centre();
    root.Input(InputEvent::Click(on));
    root.Input(InputEvent::Click(on, 1, false));
    EXPECT_TRUE(freed_in_signal);
    EXPECT_EQ(root.Content().ChildCount(), 0u) << "freed once the input was handled";
    EXPECT_EQ(root.Focused(), nullptr);
    EXPECT_EQ(root.Hovered(), nullptr);
    EXPECT_FALSE(root.Input(InputEvent::Click(on, 1, false))) << "no capture left over";

    // A list freeing itself on the press that picks a row: the capture taken for the press is let go of with it.
    ItemList &picked = root.Content().Add<ItemList>();
    picked.AddItem("one");
    picked.SetPlace({0.0f, 0.0f}, {100.0f, 30.0f});
    root.Layout();
    picked.item_activated.Connect([&](int) { picked.QueueFree(); });
    root.Input(InputEvent::Click({10.0f, 5.0f}));
    EXPECT_EQ(root.Content().ChildCount(), 0u);
    EXPECT_FALSE(root.Input(InputEvent::Click({10.0f, 5.0f}, 1, false)));

    // From Process: hidden from drawing at once, freed after the tick.
    struct Expiring final : Control {
        void Process() override { QueueFree(); }
    };
    root.Content().Add<Expiring>();
    root.Content().Add<Box>(Vec2{10.0f, 10.0f});
    root.Process();
    ASSERT_EQ(root.Content().ChildCount(), 1u);
}

TEST(UiNode, FocusLostToAControlTakenOutByAFocusSignalIsNotGiven) {
    Root  root;
    Box  &first = root.Content().Add<Box>(Vec2{10.0f, 10.0f});
    first.focus_mode = FocusMode::All;
    auto  second_owned = std::make_unique<Box>(Vec2{10.0f, 10.0f});
    Box  *second = second_owned.get();
    second->focus_mode = FocusMode::All;
    root.Content().AddChild(std::move(second_owned));
    first.GrabFocus();
    int entered = 0;
    second->focus_entered.Connect([&] { entered++; });
    std::unique_ptr<Control> kept;
    first.focus_exited.Connect([&] { kept = root.Content().RemoveChild(*second); });
    root.SetFocus(second);
    EXPECT_EQ(entered, 0);
    EXPECT_EQ(root.Focused(), nullptr);
}

TEST(UiNode, AControlGrowsToItsMinimumSizeTheWayItsGrowDirectionSays) {
    Root root;
    Box &forward = root.Content().Add<Box>(Vec2{40.0f, 10.0f});
    forward.SetPlace({100.0f, 50.0f}, {});
    Box &back = root.Content().Add<Box>(Vec2{40.0f, 10.0f});
    back.SetPlace({100.0f, 50.0f}, {});
    back.grow_horizontal = GrowDirection::Begin;
    back.grow_vertical = GrowDirection::Begin;
    Box &both = root.Content().Add<Box>(Vec2{40.0f, 10.0f});
    both.SetPlace({100.0f, 50.0f}, {});
    both.grow_horizontal = GrowDirection::Both;
    root.Layout();
    EXPECT_EQ(forward.GetRect(), (Rect2{100.0f, 50.0f, 40.0f, 10.0f}));
    EXPECT_EQ(back.GetRect(), (Rect2{60.0f, 40.0f, 40.0f, 10.0f})) << "its right and bottom edges on the point";
    EXPECT_EQ(both.GetRect(), (Rect2{80.0f, 50.0f, 40.0f, 10.0f})) << "its middle on the point across";
}

TEST(UiNode, DrawOverComesAfterTheChildrenAndOutsideTheClip) {
    struct Framed final : Control {
        void DrawOver(Canvas &canvas, const Color &modulate) const override { canvas.DrawRect(GetRect(), Color{0.0f, 0.0f, 1.0f, 1.0f} * modulate); }
    };
    Root    root;
    Framed &framed = root.Content().Add<Framed>();
    framed.SetPlace({0.0f, 0.0f}, {50.0f, 50.0f});
    framed.clip_contents = true;
    framed.modulate.a = 0.5f;
    framed.Add<Box>(Vec2{10.0f, 10.0f}, Color{1.0f, 0.0f, 0.0f, 1.0f});
    root.Layout();
    RecordingCanvas canvas;
    root.Draw(canvas);
    ASSERT_EQ(canvas.ops.size(), 4u);
    EXPECT_EQ(canvas.ops[0].kind, "clip");
    EXPECT_EQ(canvas.ops[1].color.r, 1.0f) << "the child";
    EXPECT_EQ(canvas.ops[2].kind, "unclip");
    EXPECT_EQ(canvas.ops[3].color, (Color{0.0f, 0.0f, 1.0f, 0.5f})) << "over it, under the control's modulate";
}

TEST(UiNode, ATallyCounterStandsItsPartsWhereTheFrameworksCounterDrawsThem) {
    auto           font = std::make_shared<FixedFont>();
    Root           root;
    auto           theme = std::make_shared<Theme>();
    theme->SetFont("Label", "font", font);
    root.Content().theme = theme;
    TallyCounter &tally = root.Content().Add<TallyCounter>(1.0f);
    tally.SetPlace({100.0f, 200.0f}, {});
    tally.Set(3, 12);
    root.Layout();
    RecordingCanvas canvas;
    root.Draw(canvas);
    std::vector<RecordingCanvas::Op> text = TextOps(canvas);
    ASSERT_EQ(text.size(), 5u);
    EXPECT_EQ(text[0].rect.x, 100.0f) << "\"[\" from the left";
    EXPECT_EQ(text[1].rect.Right(), 128.0f) << "the count ending at 28";
    EXPECT_EQ(text[2].rect.x + text[2].rect.w * 0.5f, 138.0f) << "\"/\" centred on 38";
    EXPECT_EQ(text[3].rect.Right(), 173.0f) << "the total ending at 73";
    EXPECT_EQ(text[4].rect.Right(), 182.0f) << "\"]\" ending at 82";
    EXPECT_EQ(text[0].rect.y, 200.0f);
}

// A shaded picture draws its top and bottom colours, each under the modulate; one without a shade draws flat.
TEST(UiNode, AShadedPictureDrawsItsTopAndBottomColoursUnderItsModulate) {
    Root         root;
    TextureRect &shaded = root.Content().Add<TextureRect>();
    shaded.texture = {.id = 1, .size = {16.0f, 16.0f}};
    shaded.region = {0.0f, 0.0f, 16.0f, 16.0f};
    shaded.expand = true;
    shaded.SetPlace({10.0f, 20.0f}, {16.0f, 15.0f});
    shaded.shade = Corners::Vertical({1.0f, 1.0f, 1.0f, 0.25f}, {0.5f, 0.5f, 0.5f, 1.0f});
    shaded.modulate = {1.0f, 1.0f, 1.0f, 0.5f};
    TextureRect &flat = root.Content().Add<TextureRect>();
    flat.texture = {.id = 1, .size = {16.0f, 16.0f}};
    TextureRect &plain = root.Content().Add<TextureRect>();
    plain.texture = {.id = 1, .size = {16.0f, 16.0f}};
    plain.sprite_call = SpriteCall::Plain;
    TextureRect &coloured = root.Content().Add<TextureRect>();
    coloured.texture = {.id = 1, .size = {16.0f, 16.0f}};
    coloured.sprite_call = SpriteCall::MenuColoured;
    root.Layout();
    RecordingCanvas canvas;
    root.Draw(canvas);
    ASSERT_EQ(canvas.ops.size(), 5u);
    EXPECT_EQ(canvas.ops[0].kind, "shaded");
    EXPECT_EQ(canvas.ops[0].rect, (Rect2{10.0f, 20.0f, 16.0f, 15.0f})) << "expanded: its rectangle as given, a row short of its region";
    EXPECT_EQ(canvas.ops[0].color, (Color{1.0f, 1.0f, 1.0f, 0.125f}));
    EXPECT_EQ(canvas.ops[1].color, (Color{0.5f, 0.5f, 0.5f, 0.5f}));
    EXPECT_EQ(canvas.ops[2].kind, "texture");
    EXPECT_EQ(canvas.ops[3].kind, "plain");
    EXPECT_EQ(canvas.ops[4].kind, "coloured") << "the coloured call even untinted";
}

// A flipped picture reads its region backwards (as retail's negative sizes), in the rectangle it had; a shade keeps its diagonal under
// the modulate.
TEST(UiNode, AFlippedPictureReadsItsRegionBackwards) {
    Root         root;
    TextureRect &across = root.Content().Add<TextureRect>();
    across.texture = {.id = 1, .size = {64.0f, 64.0f}};
    across.region = {8.0f, 4.0f, 16.0f, 12.0f};
    across.expand = true;
    across.flip_h = true;
    across.SetPlace({10.0f, 20.0f}, {16.0f, 12.0f});
    TextureRect &down = root.Content().Add<TextureRect>();
    down.texture = {.id = 1, .size = {64.0f, 64.0f}};
    down.region = {8.0f, 4.0f, 16.0f, 12.0f};
    down.expand = true;
    down.flip_v = true;
    down.SetPlace({10.0f, 40.0f}, {16.0f, 12.0f});
    TextureRect &falling = root.Content().Add<TextureRect>();
    falling.texture = {.id = 1, .size = {64.0f, 64.0f}};
    falling.shade = Corners{.top_left = {}, .top_right = {}, .bottom_left = {}, .bottom_right = {}, .diagonal = Diagonal::Falling};
    falling.modulate = {1.0f, 1.0f, 1.0f, 0.5f};
    root.Layout();
    RecordingCanvas canvas;
    root.Draw(canvas);
    ASSERT_EQ(canvas.ops.size(), 4u);
    EXPECT_EQ(canvas.ops[0].rect, (Rect2{10.0f, 20.0f, 16.0f, 12.0f}));
    EXPECT_EQ(canvas.ops[0].source, (Rect2{24.0f, 4.0f, -16.0f, 12.0f}));
    EXPECT_EQ(canvas.ops[1].rect, (Rect2{10.0f, 40.0f, 16.0f, 12.0f}));
    EXPECT_EQ(canvas.ops[1].source, (Rect2{8.0f, 16.0f, 16.0f, -12.0f}));
    EXPECT_EQ(canvas.ops[2].kind, "shaded");
    EXPECT_EQ(canvas.ops[2].diagonal, Diagonal::Falling) << "kept under the modulate";
}

// A batch of quads draws its corners as laid out, from its own top left and under its modulate.
TEST(UiNode, AQuadBatchDrawsItsCornersFromItsPlaceUnderItsModulate) {
    Root       root;
    QuadBatch &batch = root.Content().Add<QuadBatch>();
    batch.texture = {.id = 1, .size = {64.0f, 64.0f}};
    batch.AddQuad({10.0f, 20.0f, 8.0f, 6.0f}, {32.0f, 16.0f, 8.0f, 6.0f}, {1.5f, 1.0f, 0.5f, 1.0f});
    batch.SetPlace({100.0f, 200.0f}, {});
    batch.modulate = {1.0f, 1.0f, 1.0f, 0.5f};
    root.Layout();
    RecordingCanvas canvas;
    root.Draw(canvas);
    ASSERT_EQ(canvas.ops.size(), 4u);
    EXPECT_EQ(canvas.ops[0].rect.x, 110.0f);
    EXPECT_EQ(canvas.ops[0].rect.y, 220.0f);
    EXPECT_EQ(canvas.ops[2].rect.x, 118.0f) << "the bottom right third";
    EXPECT_EQ(canvas.ops[2].rect.y, 226.0f);
    EXPECT_EQ(canvas.ops[2].source.x, 40.0f);
    EXPECT_EQ(canvas.ops[2].source.y, 22.0f);
    EXPECT_EQ(canvas.ops[3].color, (Color{1.5f, 1.0f, 0.5f, 0.5f})) << "brighter than painted where asked, faded by its modulate";
}

// A font laying text out once shapes each text the first time it's asked for, and hands the same line back after.
TEST(UiNode, ALaidOnceFontShapesEachTextOnce) {
    const auto         font = std::make_shared<FixedFont>();
    const LaidOnceFont once(font);
    const Lettering    lettering;
    const auto         first = once.Shape("Auto", 1.0f, lettering);
    const auto         again = once.Shape("Auto", 1.0f, lettering);
    EXPECT_EQ(font->shaped, 1);
    EXPECT_EQ(again->Width(), first->Width());
    once.Shape("!", 1.0f, lettering);
    once.Shape("Auto", 2.0f, lettering);
    EXPECT_EQ(font->shaped, 3) << "another text, another size";
}

// A sprite number reads right to left from its right edge, each digit a row short of its cell and the overlap into the one before, cut
// at its clip as MenuTextureClip cuts a sprite.
TEST(UiNode, ASpriteNumberStandsItsDigitsAsDrawMenuNumberDoes) {
    Root          root;
    SpriteNumber &number = root.Content().Add<SpriteNumber>();
    number.number = 307;
    number.picture = {.id = 1, .size = {256.0f, 256.0f}};
    number.digits = {0x90, 0xDC, 12.0f, 12.0f};
    number.overlap = 1;
    number.clip_top = 104.0f;
    number.SetPlace({200.0f, 100.0f}, {});
    root.Layout();
    RecordingCanvas canvas;
    root.Draw(canvas);
    ASSERT_EQ(canvas.ops.size(), 3u);
    EXPECT_EQ(canvas.ops[0].rect, (Rect2{189.0f, 104.0f, 12.0f, 7.0f})) << "the 7 first, cut 4 rows at the top";
    EXPECT_EQ(canvas.ops[1].rect.x, 178.0f);
    EXPECT_EQ(canvas.ops[2].rect.x, 167.0f);
    EXPECT_EQ(number.Left(), 167);
}

// A shaded fill draws its corners' colours under its modulate, in place of its flat colour.
TEST(UiNode, AShadedFillDrawsItsCornersUnderItsModulate) {
    Root       root;
    ColorRect &fill = root.Content().Add<ColorRect>(Color{1.0f, 0.0f, 0.0f, 1.0f});
    fill.shade = Corners::Horizontal({0.5f, 0.5f, 0.5f, 1.0f}, {0.25f, 0.25f, 0.25f, 1.0f});
    fill.modulate.a = 0.5f;
    fill.SetPlace({4.0f, 6.0f}, {30.0f, 6.0f});
    root.Layout();
    RecordingCanvas canvas;
    root.Draw(canvas);
    ASSERT_EQ(canvas.ops.size(), 1u);
    EXPECT_EQ(canvas.ops[0].kind, "rect_shaded");
    EXPECT_EQ(canvas.ops[0].color, (Color{0.5f, 0.5f, 0.5f, 0.5f}));
}

// A box fill draws as retail's fill box, its colour under its modulate.
TEST(UiNode, ABoxFillDrawsAsRetailsFillBox) {
    Root       root;
    ColorRect &fill = root.Content().Add<ColorRect>(Color{0.5f, 0.5f, 0.5f, 1.0f});
    fill.box = true;
    fill.modulate.a = 0.5f;
    fill.SetPlace({4.0f, 6.0f}, {52.0f, 4.0f});
    root.Layout();
    RecordingCanvas canvas;
    root.Draw(canvas);
    ASSERT_EQ(canvas.ops.size(), 1u);
    EXPECT_EQ(canvas.ops[0].kind, "rect_box");
    EXPECT_EQ(canvas.ops[0].color, (Color{0.5f, 0.5f, 0.5f, 0.5f}));
}

// A picture that tiles is drawn at its own size from the top left, the last of each row and column cut at its edges; a map's tiles stand in their cells,
// each from its place in the sheet.
TEST(UiNode, TiledPicturesAndMapsDrawTheirTiles) {
    Root         root;
    TextureRect &strip = root.Content().Add<TextureRect>();
    strip.texture = {.id = 1, .size = {64.0f, 64.0f}};
    strip.region = {8.0f, 16.0f, 4.0f, 6.0f};
    strip.expand = true;
    strip.stretch_mode = StretchMode::Tile;
    strip.SetPlace({10.0f, 20.0f}, {10.0f, 6.0f});
    TileMap &map = root.Content().Add<TileMap>();
    map.texture = {.id = 2, .size = {64.0f, 64.0f}};
    map.region = {0.0f, 8.0f, 8.0f, 8.0f};
    map.sheet_columns = 4;
    map.cell = {16.0f, 16.0f};
    map.modulate.a = 0.5f;
    map.tiles = {{.column = 2, .row = 1, .frame = 6, .color = {0.5f, 0.5f, 0.5f, 1.0f}}, {.column = 0, .row = 0, .frame = 0}};
    map.SetPlace({100.0f, 50.0f}, {});
    root.Layout();
    RecordingCanvas canvas;
    root.Draw(canvas);
    ASSERT_EQ(canvas.ops.size(), 5u);
    EXPECT_EQ(canvas.ops[0].rect, (Rect2{10.0f, 20.0f, 4.0f, 6.0f}));
    EXPECT_EQ(canvas.ops[1].rect, (Rect2{14.0f, 20.0f, 4.0f, 6.0f}));
    EXPECT_EQ(canvas.ops[2].rect, (Rect2{18.0f, 20.0f, 2.0f, 6.0f}));
    EXPECT_EQ(canvas.ops[2].source, (Rect2{8.0f, 16.0f, 2.0f, 6.0f}));
    EXPECT_EQ(canvas.ops[3].rect, (Rect2{132.0f, 66.0f, 16.0f, 16.0f}));
    EXPECT_EQ(canvas.ops[3].source, (Rect2{16.0f, 16.0f, 8.0f, 8.0f}));
    EXPECT_EQ(canvas.ops[3].color, (Color{0.5f, 0.5f, 0.5f, 0.5f}));
    EXPECT_EQ(canvas.ops[4].rect, (Rect2{100.0f, 50.0f, 16.0f, 16.0f}));

    // Cut to the rows of the screen it's shown between, each tile from where its own rows start.
    map.visible = false;
    strip.rows = Vec2{22.0f, 25.0f};
    canvas.ops.clear();
    root.Draw(canvas);
    ASSERT_EQ(canvas.ops.size(), 3u);
    EXPECT_EQ(canvas.ops[1].rect, (Rect2{14.0f, 22.0f, 4.0f, 3.0f}));
    EXPECT_EQ(canvas.ops[1].source, (Rect2{8.0f, 18.0f, 4.0f, 3.0f}));
    strip.rows = Vec2{26.0f, 40.0f};
    canvas.ops.clear();
    root.Draw(canvas);
    EXPECT_TRUE(canvas.ops.empty()) << "wholly over them";
    strip.region = {0.0f, 0.0f, 2.0f, 3.0f};
    strip.rows = Vec2{22.0f, 25.0f};
    canvas.ops.clear();
    root.Draw(canvas);
    ASSERT_EQ(canvas.ops.size(), 1u) << "too small a region to tile, stretched";
    EXPECT_EQ(canvas.ops[0].rect, (Rect2{10.0f, 22.0f, 10.0f, 3.0f}));
    EXPECT_EQ(canvas.ops[0].source, (Rect2{0.0f, 1.0f, 2.0f, 1.5f}));
    strip.region = {8.0f, 16.0f, 4.0f, 6.0f};
    strip.rows.reset();

    // A huge one draws only what's near the screen, from where its tiles stand; one of nothing much is stretched.
    map.visible = false;
    strip.SetPlace({-1.0e6f, 20.0f}, {1.0e9f, 1.0e9f});
    root.Layout();
    canvas.ops.clear();
    root.Draw(canvas);
    EXPECT_EQ(canvas.ops.size(), 1u) << "stretched: too many tiles";
    strip.SetPlace({-4001.0f, 20.0f}, {1.0e9f, 6.0f});
    root.Layout();
    canvas.ops.clear();
    root.Draw(canvas);
    ASSERT_FALSE(canvas.ops.empty());
    EXPECT_LE(canvas.ops.front().rect.x, -1600.0f);
    EXPECT_GT(canvas.ops.front().rect.x, -1609.0f);
    EXPECT_EQ(std::fmod(canvas.ops.front().rect.x + 4001.0f, 4.0f), 0.0f);
    EXPECT_GE(canvas.ops.back().rect.Right(), 2240.0f);
    EXPECT_LT(canvas.ops.size(), 1000u);
    strip.SetPlace({7.0f, 33.0f}, {6.0f, 13.0f});
    root.Layout();
    canvas.ops.clear();
    root.Draw(canvas);
    ASSERT_EQ(canvas.ops.size(), 6u);
    EXPECT_EQ(canvas.ops.front().rect, (Rect2{7.0f, 33.0f, 4.0f, 6.0f}));
    EXPECT_EQ(canvas.ops.back().rect, (Rect2{11.0f, 45.0f, 2.0f, 1.0f}));
    strip.region = {0.0f, 0.0f, 0.5f, 0.5f};
    canvas.ops.clear();
    root.Draw(canvas);
    EXPECT_EQ(canvas.ops.size(), 1u);
}

// A turned picture draws through the canvas's turned call, under its modulate.
TEST(UiNode, ATurnedPictureDrawsTurned) {
    Root         root;
    TextureRect &hand = root.Content().Add<TextureRect>();
    hand.texture = {.id = 1, .size = {22.0f, 40.0f}};
    hand.region = {88.0f, 0.0f, 22.0f, 40.0f};
    hand.expand = true;
    hand.SetPlace({564.0f, 54.0f}, {22.0f, 40.0f});
    hand.turn = Turn{.pivot = {12.0f, 40.0f}, .angle = 0.5f, .call = TurnCall::Editor};
    root.Layout();
    RecordingCanvas canvas;
    root.Draw(canvas);
    ASSERT_EQ(canvas.ops.size(), 1u);
    EXPECT_EQ(canvas.ops[0].kind, "turned");
    EXPECT_EQ(canvas.ops[0].rect, (Rect2{564.0f, 54.0f, 22.0f, 40.0f}));
}
