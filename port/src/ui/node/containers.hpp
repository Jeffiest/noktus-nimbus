#pragma once

#include "ui/node/control.hpp"

/**
 * Containers (Godot's): controls that place their children themselves, by the children's minimum sizes and size flags, so a screen says
 * what goes where rather than at which pixel. Their spacing and margins come from the theme.
 */
namespace dc::ui::node {

/** A control that places its children. Each child is fitted into the slot the container gives it by its size flags. */
class Container : public Control {
public:
    std::string_view ThemeType() const override { return "Container"; }

protected:
    /** Puts a child in a slot: filling it each way its flags say, else at its minimum size at the slot's start, middle or end. */
    static void FitChild(Control &child, const Rect2 &slot);

    /** Its visible children, in order. */
    std::vector<Control *> VisibleChildren() const;
};

/**
 * Children in a row (HBox) or a column (VBox), `separation` apart (the theme's, Box's constant). Each is at least its minimum size along the
 * row; what room is left goes to the children that expand, by their stretch ratios, or, where none does, leaves them at the start, middle or
 * end (`alignment`). Across the row each fills the box, or sits as its flags say.
 */
class BoxContainer : public Container {
public:
    explicit BoxContainer(bool vertical) : m_vertical(vertical) {}

    BoxAlignment alignment = BoxAlignment::Begin;

    std::string_view ThemeType() const override { return m_vertical ? "VBoxContainer" : "HBoxContainer"; }
    Vec2             MinimumSize() const override;

protected:
    void LayoutChildren() override;

private:
    bool m_vertical;
};

class HBoxContainer final : public BoxContainer {
public:
    HBoxContainer() : BoxContainer(false) {}
};

class VBoxContainer final : public BoxContainer {
public:
    VBoxContainer() : BoxContainer(true) {}
};

/** Its children over its whole rectangle, less the theme's margins (MarginContainer's margin_left, _top, _right, _bottom constants). */
class MarginContainer final : public Container {
public:
    std::string_view ThemeType() const override { return "MarginContainer"; }
    Vec2             MinimumSize() const override;

protected:
    void LayoutChildren() override;

private:
    Margins MarginsFromTheme() const;
};

/** Its children at their minimum sizes, centred in it. */
class CenterContainer final : public Container {
public:
    std::string_view ThemeType() const override { return "CenterContainer"; }
    Vec2             MinimumSize() const override;

protected:
    void LayoutChildren() override;
};

/** Its theme's "panel" surface under its children, which sit inside the surface's content margins (Godot's PanelContainer). */
class PanelContainer : public Container {
public:
    std::string_view ThemeType() const override { return "PanelContainer"; }
    Vec2             MinimumSize() const override;

protected:
    void Draw(Canvas &canvas, const Color &modulate) const override;
    void LayoutChildren() override;

private:
    Margins Inset() const;
};

/**
 * Children in a grid `columns` wide, filled row by row, `h_separation` and `v_separation` apart (GridContainer's constants). Each column is as
 * wide as its widest child's minimum and each row as tall as its tallest; columns and rows with a child that expands share the spare room.
 */
class GridContainer final : public Container {
public:
    int columns = 1;

    std::string_view ThemeType() const override { return "GridContainer"; }
    Vec2             MinimumSize() const override;

protected:
    void LayoutChildren() override;
};

} // namespace dc::ui::node
