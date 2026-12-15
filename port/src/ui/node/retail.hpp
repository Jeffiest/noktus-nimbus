#pragma once

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "ui/framework/buttons.hpp"
#include "ui/framework/dialogs.hpp"
#include "ui/framework/surfaces.hpp"
#include "ui/framework/text.hpp"
#include "ui/framework/types.hpp"
#include "ui/framework/widgets.hpp"
#include "ui/node/game_font.hpp"
#include "ui/node/theme.hpp"
#include "ui/node/widgets.hpp"

/**
 * Retail's looks for the control tree (docs/UI_FRAMEWORK.md, "The retail theme"): the theme screens are drawn with to look as retail's
 * menus do, and the pieces of retail's art that are more than a picture (a window plate, the game's plate buttons, the selection frame,
 * the pointing hand), drawn by the framework's retail drawing. A screen built on these looks as the framework drew it before, pixel for
 * pixel.
 */
namespace dc::ui::node {

/**
 * The retail theme: the game's font (white, with its shadow) for text, the menus' sounds for a cursor moving ("menu_cursor"), a choice
 * taken ("menu_confirm") or refused ("menu_refuse"), and the selection frame as a plate button's focus.
 */
std::shared_ptr<const Theme> RetailTheme();

/**
 * The retail theme for a screen retail doesn't have (a catalogue, the journal's pages): text it draws on the game's text renderer is laid
 * out without drawing on the game's random numbers (GameFont's keep_game_random).
 */
std::shared_ptr<const Theme> PortScreenTheme();

/**
 * Adds a label of the game's font at a scale and in one of its palette colours (ColorWhite...), standing on a point: its top left there, or
 * its middle or right edge by `align`, as the framework's Label draws at a point.
 */
Label &AddGameLabel(Control &parent, std::string text, float x, float y, float scale, u32 color, HAlign align = HAlign::Left);

/** The game's alpha (0x80 opaque) for a control's modulate. */
int GameAlpha(const Color &modulate);

/** A window plate of one of the framework's presets (TrackerWindow). */
class RetailWindowBox final : public StyleBox {
public:
    explicit RetailWindowBox(WindowPreset preset = WindowPreset::BlueStone, bool ready_text_first = false)
        : preset(preset), ready_text_first(ready_text_first) {}
    void Draw(Canvas &canvas, const Rect2 &rect, const Color &modulate) const override;

    WindowPreset preset;
    bool         ready_text_first; /**< Readies the message texture before the plate, as the modals always have. */
};

/** The stone banner with its title (TrackerWindow::DrawStoneBanner, gold by default) over its rectangle, at a brightness (0x80 as painted). */
class StoneBanner final : public Control {
public:
    explicit StoneBanner(std::string title = {}) : title(std::move(title)) { mouse_filter = MouseFilter::Ignore; }
    std::string_view ThemeType() const override { return "StoneBanner"; }

    std::string title;
    int         brightness = 0x80;
    TextStyle   title_style{.color = ColorGold, .drop_shadow = true, .align = Alignment::Center, .scale = metrics::kScaleHeader};

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;
};

/** The recessed line between panes (Divider), down its rectangle's left edge or along its top. */
class RetailDivider final : public Control {
public:
    explicit RetailDivider(bool vertical = true) : vertical(vertical) { mouse_filter = MouseFilter::Ignore; }
    std::string_view ThemeType() const override { return "RetailDivider"; }

    bool vertical;

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;
};

/** A tally, "[done/total]", as the framework's counter lays it out, gold once complete; its top left at its place. */
class TallyCounter final : public Control {
public:
    explicit TallyCounter(float size = 1.0f);
    std::string_view ThemeType() const override { return "TallyCounter"; }

    void Set(int done, int total);

private:
    std::array<Label *, 5> m_parts{};
};

/**
 * An item's icon (ItemIcon, with its shadow) and a line of text after it, lettered as a label (its theme's "font", "font_size" and colours,
 * or label_settings): the icon `icon_size` across at `icon_offset` from the top left, the text `text_indent` in where there's an icon to
 * draw, at the left edge where there isn't (no item, or one without an icon).
 */
class ItemLabel final : public Control {
public:
    ItemLabel(int item_no = -1, std::string text = {}) : item_no(item_no), text(std::move(text)) { mouse_filter = MouseFilter::Ignore; }
    std::string_view ThemeType() const override { return "Label"; }
    Vec2             MinimumSize() const override;

    int                      item_no;
    std::string              text;
    Vec2                     icon_offset{2.0f, -1.0f};
    float                    icon_size = 20.0f;
    float                    text_indent = 32.0f;
    std::optional<Lettering> label_settings;

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;

private:
    const TextBlock &Shaped() const;

    mutable TextBlock m_block;
};

/** Retail's progress bar (ProgressBar: a recessed well, a gradient fill, its text over it) over its rectangle. */
class RetailProgressBar final : public Control {
public:
    RetailProgressBar() { mouse_filter = MouseFilter::Ignore; }
    std::string_view ThemeType() const override { return "RetailProgressBar"; }

    float            progress = 0.0f; /**< 0 to 1. */
    std::string      text;
    ProgressBarStyle style{};

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;
};

/** Retail's tab plate (TabPlate) along its rectangle's top, from its left edge to its right. */
class RetailTabPlate final : public Control {
public:
    RetailTabPlate() { mouse_filter = MouseFilter::Ignore; }
    std::string_view ThemeType() const override { return "RetailTabPlate"; }

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;
};

/** Retail's pulsing corner brackets (Brackets) round its rectangle; the pulse moves on each time it's drawn, as the framework's does. */
class RetailBrackets final : public Control {
public:
    /** Pulses brackets of its own, or ones a screen keeps. */
    explicit RetailBrackets(Brackets *kept = nullptr) : m_kept(kept) { mouse_filter = MouseFilter::Ignore; }
    std::string_view ThemeType() const override { return "RetailBrackets"; }

    /** A texture block made resident before drawing (a screen's whose texture the brackets' picture is in); -1 for none. */
    int ready_block = -1;

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;

private:
    Brackets        *m_kept;
    mutable Brackets m_own;
};

/**
 * Retail's scroll bar (ScrollBar) down its rectangle's height at its left edge, for `total` rows of which `shown` show from `first`; the
 * bar's state (how long it stays lit after a move) is a screen's, which moves it on (ScrollBar::Update).
 */
class RetailScrollBar final : public Control {
public:
    explicit RetailScrollBar(ScrollBar &kept) : m_bar(kept) { mouse_filter = MouseFilter::Ignore; }
    std::string_view ThemeType() const override { return "RetailScrollBar"; }

    int total = 0;
    int shown = 0;
    int first = 0;
    /** A texture block made resident before drawing; -1 for none. */
    int ready_block = -1;

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;

private:
    ScrollBar &m_bar;
};

/**
 * Retail's list (the framework's ListView) as a control: its children are its rows, one per entry, placed in the list's visible slots and
 * hidden out of them. It keeps the choice and the scrolling, reads the pad and the menu pointer as ListView does (HandleInput), and draws
 * the scroll bar, the brackets round the chosen row and the hand over its rows.
 */
class RetailList final : public Container {
public:
    explicit RetailList(const ListViewConfig &config = {}) : m_list(config) { mouse_filter = MouseFilter::Ignore; }
    std::string_view ThemeType() const override { return "RetailList"; }

    ListView       &List() { return m_list; }
    const ListView &List() const { return m_list; }
    int       Count() const { return static_cast<int>(ChildCount()); }

    /** A tick's pad and pointer, as ListView::HandleInput; true if the choice moved. */
    bool HandleInput(const std::function<void(int)> &on_confirm = {}, const std::function<void()> &on_cancel = {}) {
        return m_list.HandleInput(Count(), on_confirm, on_cancel);
    }

protected:
    void LayoutChildren() override;
    void DrawOver(Canvas &canvas, const Color &modulate) const override;

private:
    mutable ListView m_list; /**< Drawing moves its hand, brackets and bar on. */
};

/**
 * Retail's selection frame (the battle menu's "stayframe", DrawMenuWaku), drawn over a rectangle grown by `grow` on each side (negative
 * shrinks it).
 */
class RetailStayFrame final : public StyleBox {
public:
    explicit RetailStayFrame(const Margins &grow = {}) : grow(grow) {}
    void Draw(Canvas &canvas, const Rect2 &rect, const Color &modulate) const override;

    Margins grow;
};

/** One of the game's plate buttons with its word (BevelButton): lit from below while `lit`; its theme's "focus" box over it while focused. */
class PlateButton final : public BaseButton {
public:
    explicit PlateButton(std::string text = {}, const ButtonStyle &style = ButtonStyle::Thick()) : text(std::move(text)), style(style) {}

    std::string_view ThemeType() const override { return "PlateButton"; }

    std::string text;
    ButtonStyle style;
    bool        lit = false;

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;
};

/**
 * The pointing hand (the framework's Cursor), sliding to `offset` from the top left of `target`, or of the control with focus where it has
 * none; not drawn while there's neither. It moves a hand of its own, or one a screen keeps across its draws.
 */
class MenuHand final : public Control {
public:
    explicit MenuHand(Cursor *kept = nullptr, Vec2 offset = {}) : offset(offset), m_kept(kept) { mouse_filter = MouseFilter::Ignore; }

    Vec2           offset;
    const Control *target = nullptr;
    /** A fingertip spot it points at (Cursor::PointAt: the hand's corner 26 left and 14 up of it), over target and focus. */
    std::optional<Vec2> point;
    /** Whether it follows the mouse's pointer while `pointer` holds one (Cursor::SetPointer), and the pad's way while not. */
    bool                takes_pointer = false;
    std::optional<Vec2> pointer;

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;

private:
    Cursor        *m_kept;
    mutable Cursor m_own;
};

/**
 * A number in one of retail's sprite digit sets (DrawMenuNumber): its digits read right to left from the rectangle's right edge, each
 * `digits.w` wide from the cell of 0 at `digits` onward and `overlap` pixels into the one before, drawn a row shorter than its cell and cut
 * at `clip_top` and `clip_bottom` as MenuTextureClip cuts a sprite. White draws as painted; a tint draws through the coloured call, as
 * retail's coloured numbers did.
 */
class SpriteNumber final : public Control {
public:
    SpriteNumber() { mouse_filter = MouseFilter::Ignore; }
    std::string_view ThemeType() const override { return "SpriteNumber"; }

    int        number = 0;
    TextureRef picture{};
    Rect2      digits{};
    int        overlap = 0;
    /** Another of the picture's digit sets: the 0 moved `frame` times this far, in texels (a number shown as low, or as too many). */
    Vec2       frame_step{};
    int        frame = 0;
    float      clip_top = 0.0f;
    float      clip_bottom = 480.0f;
    /** Which of retail's sprite calls its digits are drawn through (the coloured one for DrawMenuNumber's tinted form). */
    SpriteCall sprite_call = SpriteCall::Menu;

    /** Where its leftmost digit starts, as DrawMenuNumber gives it back. */
    int Left() const;

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;
};

/**
 * A title in the menu captions' lettering over a painted one (caption::DrawTitle: the load screen's LOAD), its letters stretched over the
 * painted letters' span (`left` to `right`, `top` to `bottom` of the picture at its top left); the painted picture itself, drawn into its
 * rectangle, where the captions' font isn't there.
 */
class CaptionTitle final : public Control {
public:
    CaptionTitle() { mouse_filter = MouseFilter::Ignore; }
    std::string_view ThemeType() const override { return "CaptionTitle"; }

    std::string text;
    float       left = 0.0f;
    float       right = 0.0f;
    float       top = 0.0f;
    float       bottom = 0.0f;
    float       space = 0.0f;
    TextureRef  painted{};
    Rect2       painted_region{};

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;
};

} // namespace dc::ui::node
