#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "ui/node/containers.hpp"
#include "ui/node/control.hpp"

/**
 * The controls screens are built from (docs/UI_FRAMEWORK.md, "Widgets", after Godot's): fills, pictures, text, buttons, bars and lists.
 * Each takes its looks from its theme under its type ("Label", "Button"), and the mouse and the pad itself.
 */
namespace dc::ui::node {

/** A rectangle of one colour. */
class ColorRect : public Control {
public:
    explicit ColorRect(const Color &fill = {}) : color(fill) { mouse_filter = MouseFilter::Ignore; }

    std::string_view ThemeType() const override { return "ColorRect"; }

    Color color;
    /** A colour at each corner, times the modulate, shading between them (Canvas::DrawRectShaded), in place of `color`; none: flat. */
    std::optional<Corners> shade;
    /** Filled as retail's fill box fills (Canvas::DrawRectBox), at whole pixels and rows. */
    bool box = false;

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;
};

/** A surface: its theme's "panel" style box over its rectangle. */
class Panel : public Control {
public:
    std::string_view ThemeType() const override { return "Panel"; }

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;
};

/** How a TextureRect fits its picture to its rectangle. */
enum class StretchMode : std::uint8_t {
    Scale,              /**< Stretched over all of it. */
    Keep,               /**< At its own size, at the top left. */
    KeepCentered,       /**< At its own size, in the middle. */
    KeepAspectCentered, /**< As large as fits without changing its shape, in the middle. */
    Tile,               /**< At its own size, again and again from the top left, the last of each row and column cut at its edges. */
};

/** A picture, or a region of one. */
class TextureRect : public Control {
public:
    TextureRect() { mouse_filter = MouseFilter::Ignore; }

    std::string_view ThemeType() const override { return "TextureRect"; }
    Vec2             MinimumSize() const override;

    TextureRef  texture{};
    Rect2       region{}; /**< The region drawn, in texels; empty: the whole picture. */
    StretchMode stretch_mode = StretchMode::Scale;
    static constexpr float kSmallestTile = 4.0f; /**< The least, in texels, a region may be across or down to tile. */
    bool        expand = false; /**< Whether it may be smaller than the region (else that's its minimum size). */

    /** A colour at each corner, times the modulate, shading between them (Canvas::DrawTextureShaded); none: flat. */
    std::optional<Corners> shade;
    /** Turned about a point through one of retail's turned sprites (Canvas::DrawTextureTurned); none: upright. */
    std::optional<Turn> turn;
    /** Which of retail's sprite calls it's drawn through (Canvas::DrawTextureAs), as retail drew some of its menus' pictures. */
    SpriteCall sprite_call = SpriteCall::Menu;
    bool       flip_h = false; /**< Drawn mirrored left to right (its region read from right to left, as retail's negative widths). */
    bool       flip_v = false; /**< Drawn upside down (its region read from bottom to top, as retail's negative heights). */

    /** A strip of pictures: the region moved `frame` times this far over the texture (a number's digit, an animation's step). */
    Vec2 frame_step{};
    int  frame = 0;
    /**
     * The screen's rows it's drawn between, top (x) and bottom (y), cut as MenuTextureClip cuts a scrolling board's pictures: one wholly
     * outside them is drawn whole, so hide it. A shade's colours span what's left.
     */
    std::optional<Vec2> rows;

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;

private:
    Rect2 Source() const;
};

/**
 * A grid of tiles out of one picture (a map's cells): which stands in each cell, and its colour, is its screen's to say. The picture's tiles
 * stand beside each other in rows of `sheet_columns`, from `region`, the first.
 */
class TileMap : public Control {
public:
    TileMap() { mouse_filter = MouseFilter::Ignore; }

    std::string_view ThemeType() const override { return "TileMap"; }

    TextureRef           texture{};
    Rect2                region{};
    int                  sheet_columns = 1;
    Vec2                 cell{}; /**< How big each cell is drawn. */
    SpriteCall           sprite_call = SpriteCall::Menu;
    std::vector<MapTile> tiles; /**< Drawn in order. */

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;
};

/**
 * Quads a screen laid out itself, drawn from one picture in one batch (Canvas::DrawQuads): the message windows' letters, their outlines and
 * symbols. Their corners stand from its top left; its modulate tints them.
 */
class QuadBatch : public Control {
public:
    QuadBatch() { mouse_filter = MouseFilter::Ignore; }

    std::string_view ThemeType() const override { return "QuadBatch"; }

    TextureRef              texture{};
    std::vector<QuadVertex> vertices; /**< Four corners a quad: top left, top right, bottom right, bottom left. */

    /** A quad from a rectangle of the picture (`source`, as the picture's texture takes it) into `dest`, at a colour. */
    void AddQuad(const Rect2 &dest, const Rect2 &source, const Color &color);

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;
};

/** A picture stretched as a nine-patch: its corners kept as painted, its edges and middle stretched (StyleBoxTexture). */
class NinePatchRect : public Control {
public:
    NinePatchRect() { mouse_filter = MouseFilter::Ignore; }

    std::string_view ThemeType() const override { return "NinePatchRect"; }
    Vec2             MinimumSize() const override { return {patch.left + patch.right, patch.top + patch.bottom}; }

    TextureRef texture{};
    Rect2      region{};
    Margins    patch{};
    bool       draw_center = true;

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;
};

/** Where text or content stands up and down in its rectangle. */
enum class VAlign : std::uint8_t { Top, Center, Bottom };

/**
 * Text shaped by a font at a size and lettering, on one line or wrapped at spaces to a width, and reshaped only when one of those changes:
 * the text of a label, a button, a list's rows.
 */
class TextBlock {
public:
    /** Shapes it, unless it's shaped so already. A wrap of 0 or less keeps it on one line (bar its own line breaks). */
    void Set(std::string_view text, std::shared_ptr<const Font> font, float size, const Lettering &lettering, float wrap = 0.0f);

    /** Its widest line's width, and its lines' height with `line_spacing` between them. */
    Vec2 Size(float line_spacing = 0.0f) const;

    std::size_t LineCount() const { return m_lines.size() + m_breaks; }

    /** Draws it in `rect`, each line placed across by `align`, the lines together up and down by `valign`. */
    void Draw(Canvas &canvas, const Rect2 &rect, HAlign align, VAlign valign, const Color &modulate, float line_spacing = 0.0f) const;

private:
    std::string                            m_text;
    std::shared_ptr<const Font>            m_font;
    float                                  m_size = 0.0f;
    Lettering                              m_lettering{};
    float                                  m_wrap = 0.0f;
    bool                                   m_shaped = false;
    std::vector<std::unique_ptr<TextLine>> m_lines;
    std::size_t                            m_breaks = 0; /**< Line breaks in a text its font lays out whole. */
};

/** A control's lettering from its theme: `color_name`'s colour (else "font_color"), "font_outline_color", "outline_size", "shadow". */
Lettering ThemeLettering(const Control &control, std::string_view color_name = "font_color");

/**
 * Text, on one line or wrapped to its width. Its font, size and lettering come from its theme ("font", "font_size", and "font_color",
 * "font_outline_color", "outline_size", "shadow"), or from `label_settings` where set.
 */
class Label : public Control {
public:
    explicit Label(std::string text = {}) : m_text(std::move(text)) { mouse_filter = MouseFilter::Ignore; }

    std::string_view ThemeType() const override { return "Label"; }
    Vec2             MinimumSize() const override;

    const std::string &Text() const { return m_text; }
    void               SetText(std::string text) { m_text = std::move(text); }

    HAlign                   horizontal_alignment = HAlign::Left;
    VAlign                   vertical_alignment = VAlign::Top;
    bool                     autowrap = false;   /**< Wraps at spaces to its width (its minimum width is then none). */
    float                    line_spacing = 0.0f; /**< Added between lines, in logical pixels. */
    std::optional<Lettering> label_settings;     /**< Its lettering, over its theme's. */

    /** The lettering it draws with: label_settings, or its theme's. */
    Lettering CurrentLettering() const;

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;

private:
    /** Its text shaped with its looks, wrapped to `wrap` where it wraps. */
    const TextBlock &Shaped(float wrap) const;

    std::string       m_text;
    mutable TextBlock m_block;
};

/**
 * A control pressed by Accept while focused, or by a click (Godot's BaseButton): `pressed` when it is. A toggle button stays down until
 * pressed again. Draws its theme's style box for its state ("normal", "hover", "pressed", "disabled"), "focus" over it while it has focus.
 */
class BaseButton : public Control {
public:
    BaseButton() { focus_mode = FocusMode::All; }

    bool GuiInput(const InputEvent &event) override;

    bool disabled = false;
    bool toggle_mode = false;
    bool button_pressed = false; /**< A toggle button's state. */

    /** Presses it as Accept or a click does (if it isn't disabled). */
    void Press();

    Signal<>     pressed;
    Signal<bool> toggled;

    /** Its look's state, from most to least telling. */
    enum class State : std::uint8_t { Disabled, Pressed, Hover, Normal };
    State DrawState() const;

protected:
    /** Draws its state's style box, and the focus box over it while focused; the content's rectangle. */
    Rect2 DrawSurface(Canvas &canvas, const Color &modulate) const;

    bool m_held = false; /**< The mouse went down on it and hasn't come up. */
};

/** A button with a line of text and an optional picture before it. Text colours by state: "font_color", "font_hover_color"... */
class Button : public BaseButton {
public:
    explicit Button(std::string text = {}) : m_text(std::move(text)) {}

    std::string_view ThemeType() const override { return "Button"; }
    Vec2             MinimumSize() const override;

    const std::string &Text() const { return m_text; }
    void               SetText(std::string text) { m_text = std::move(text); }

    TextureRef icon{};
    HAlign     alignment = HAlign::Center;

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;

private:
    /** Its text shaped in its state's colour. */
    const TextBlock &Shaped() const;

    std::string       m_text;
    mutable TextBlock m_block;
};

/** A bar filled to a value between a least and a most: its theme's "background" style box, "fill" over it as far as the value goes. */
class ProgressBar : public Control {
public:
    ProgressBar() { mouse_filter = MouseFilter::Ignore; }

    std::string_view ThemeType() const override { return "ProgressBar"; }
    Vec2             MinimumSize() const override;

    float min_value = 0.0f;
    float max_value = 100.0f;
    float value = 0.0f;
    bool  vertical = false; /**< Fills from the bottom up rather than from the left. */

    /** How full it is, 0 to 1. */
    float Ratio() const;

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;
};

/**
 * Its one child, larger than it, seen through its rectangle and scrolled up and down by the wheel or its bar, and to keep the focused control
 * in view. Its bar's looks: "scroll" and "grabber" (style boxes) and "bar_width" (a constant).
 */
class ScrollContainer : public Container {
public:
    ScrollContainer() { clip_contents = true; }

    std::string_view ThemeType() const override { return "ScrollContainer"; }
    Vec2             MinimumSize() const override;
    bool             GuiInput(const InputEvent &event) override;

    float scroll = 0.0f;       /**< How far down it's scrolled, in logical pixels. */
    float wheel_step = 24.0f;  /**< How far a wheel step scrolls. */
    bool  follow_focus = true; /**< Scrolls to a focused control under it. */

    /** How far it can scroll. */
    float MaxScroll() const;

    /** Scrolls the least that shows all of `control` (a control under it), or its top where it's taller than the view. */
    void EnsureVisible(const Control &control);

protected:
    void LayoutChildren() override;
    void Draw(Canvas &canvas, const Color &modulate) const override;

private:
    float       BarWidth() const;
    float       m_content_height = 0.0f;
    const void *m_followed = nullptr; /**< The focused control last scrolled to; compared, never used. */
};

/**
 * A list of rows to choose from, scrolling to keep the chosen one in view: Up and Down move the choice (`item_selected`), Accept or a click
 * on the chosen row picks it (`item_activated`). Looks: "panel", "selected" and "cursor" style boxes, "font_color",
 * "font_selected_color", "font_disabled_color", "row_height" and "icon_separation".
 */
class ItemList : public Control {
public:
    ItemList() {
        focus_mode = FocusMode::All;
        clip_contents = true;
    }

    struct Item {
        std::string text;
        TextureRef  icon{};
        bool        disabled = false;
    };

    std::string_view ThemeType() const override { return "ItemList"; }
    Vec2             MinimumSize() const override;
    bool             GuiInput(const InputEvent &event) override;

    int  AddItem(std::string text, TextureRef icon = {});
    void Clear();

    std::size_t ItemCount() const { return m_items.size(); }
    Item       &GetItem(std::size_t index) { return m_items[index]; }

    /** The chosen row; -1 for none. */
    int  Selected() const { return m_selected; }
    void Select(int index);

    /** The first row shown. */
    int FirstVisible() const { return m_first; }

    /** How many rows its rectangle shows. */
    int VisibleRows() const;

    Signal<int> item_selected;
    Signal<int> item_activated;

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;

private:
    float RowHeight() const;
    void  Reveal();
    int   RowAt(Vec2 point) const;

    std::vector<Item>              m_items;
    mutable std::vector<TextBlock> m_blocks; /**< Each row's text, shaped with the list's looks. */
    int                            m_selected = -1;
    int                            m_first = 0;
};

} // namespace dc::ui::node
