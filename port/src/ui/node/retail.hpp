#pragma once

#include <memory>
#include <string>

#include "ui/framework/buttons.hpp"
#include "ui/framework/surfaces.hpp"
#include "ui/framework/types.hpp"
#include "ui/framework/widgets.hpp"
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

/** The game's alpha (0x80 opaque) for a control's modulate. */
int GameAlpha(const Color &modulate);

/** A window plate of one of the framework's presets (TrackerWindow). */
class RetailWindowBox final : public StyleBox {
public:
    explicit RetailWindowBox(WindowPreset preset = WindowPreset::BlueStone) : preset(preset) {}
    void Draw(Canvas &canvas, const Rect2 &rect, const Color &modulate) const override;

    WindowPreset preset;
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
 * The pointing hand (the framework's Cursor), sliding to `offset` from the top left of the control with focus; not drawn while nothing has
 * focus. It moves a hand of its own, or one a screen keeps across its draws.
 */
class MenuHand final : public Control {
public:
    explicit MenuHand(Cursor *kept = nullptr, Vec2 offset = {}) : offset(offset), m_kept(kept) { mouse_filter = MouseFilter::Ignore; }

    Vec2 offset;

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;

private:
    Cursor        *m_kept;
    mutable Cursor m_own;
};

} // namespace dc::ui::node
