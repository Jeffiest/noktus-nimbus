#include "ui/node/containers.hpp"

#include <algorithm>
#include <vector>

namespace dc::ui::node {

namespace {

// Along one axis: where a child of `least` sits in a slot from `start`, `extent` long, by its flags.
void FitAxis(std::uint8_t flags, float start, float extent, float least, float &pos, float &size) {
    if (flags & kSizeFill) {
        pos = start;
        size = std::max(extent, least);
        return;
    }
    size = least;
    if (flags & kSizeShrinkCenter) {
        pos = start + (extent - least) * 0.5f;
    } else if (flags & kSizeShrinkEnd) {
        pos = start + extent - least;
    } else {
        pos = start;
    }
}

} // namespace

void Container::FitChild(Control &child, const Rect2 &slot) {
    const Vec2 least = child.CombinedMinimumSize();
    Rect2      rect{};
    FitAxis(child.size_flags_horizontal, slot.x, slot.w, least.x, rect.x, rect.w);
    FitAxis(child.size_flags_vertical, slot.y, slot.h, least.y, rect.y, rect.h);
    child.SetRect(rect);
}

std::vector<Control *> Container::VisibleChildren() const {
    std::vector<Control *> out;
    for (std::size_t i = 0; i < ChildCount(); i++) {
        if (Child(i).visible) {
            out.push_back(&Child(i));
        }
    }
    return out;
}

Vec2 BoxContainer::MinimumSize() const {
    const std::vector<Control *> children = VisibleChildren();
    const float                  separation = ThemeConstant("separation", 4.0f);
    float                        along = 0.0f;
    float                        across = 0.0f;
    for (const Control *child : children) {
        const Vec2 least = child->CombinedMinimumSize();
        along += m_vertical ? least.y : least.x;
        across = std::max(across, m_vertical ? least.x : least.y);
    }
    if (children.size() > 1) {
        along += separation * static_cast<float>(children.size() - 1);
    }
    return m_vertical ? Vec2{across, along} : Vec2{along, across};
}

void BoxContainer::LayoutChildren() {
    const std::vector<Control *> children = VisibleChildren();
    if (children.empty()) {
        return;
    }
    const Rect2 &box = GetRect();
    const float  separation = ThemeConstant("separation", 4.0f);
    const float  available = m_vertical ? box.h : box.w;
    std::vector<float> sizes;
    float              used = separation * static_cast<float>(children.size() - 1);
    float              ratios = 0.0f;
    for (const Control *child : children) {
        const Vec2 least = child->CombinedMinimumSize();
        sizes.push_back(m_vertical ? least.y : least.x);
        used += sizes.back();
        if ((m_vertical ? child->size_flags_vertical : child->size_flags_horizontal) & kSizeExpand) {
            ratios += std::max(child->stretch_ratio, 0.0f);
        }
    }
    const float spare = std::max(0.0f, available - used);
    float       start = m_vertical ? box.y : box.x;
    if (ratios > 0.0f) {
        for (std::size_t i = 0; i < children.size(); i++) {
            const Control *child = children[i];
            if ((m_vertical ? child->size_flags_vertical : child->size_flags_horizontal) & kSizeExpand) {
                sizes[i] += spare * std::max(child->stretch_ratio, 0.0f) / ratios;
            }
        }
    } else if (alignment == BoxAlignment::Center) {
        start += spare * 0.5f;
    } else if (alignment == BoxAlignment::End) {
        start += spare;
    }
    for (std::size_t i = 0; i < children.size(); i++) {
        // Along the row each takes the size its share decided; across it, its flags place it.
        Control   &child = *children[i];
        const Vec2 least = child.CombinedMinimumSize();
        Rect2      rect{};
        if (m_vertical) {
            rect.y = start;
            rect.h = sizes[i];
            FitAxis(child.size_flags_horizontal, box.x, box.w, least.x, rect.x, rect.w);
        } else {
            rect.x = start;
            rect.w = sizes[i];
            FitAxis(child.size_flags_vertical, box.y, box.h, least.y, rect.y, rect.h);
        }
        child.SetRect(rect);
        start += sizes[i] + separation;
    }
}

Margins MarginContainer::MarginsFromTheme() const {
    return {ThemeConstant("margin_left"), ThemeConstant("margin_top"), ThemeConstant("margin_right"), ThemeConstant("margin_bottom")};
}

Vec2 MarginContainer::MinimumSize() const {
    const Margins margins = MarginsFromTheme();
    Vec2          least{};
    for (const Control *child : VisibleChildren()) {
        const Vec2 own = child->CombinedMinimumSize();
        least = {std::max(least.x, own.x), std::max(least.y, own.y)};
    }
    return {least.x + margins.left + margins.right, least.y + margins.top + margins.bottom};
}

void MarginContainer::LayoutChildren() {
    const Margins margins = MarginsFromTheme();
    const Rect2  &box = GetRect();
    const Rect2   inner{box.x + margins.left, box.y + margins.top, box.w - margins.left - margins.right, box.h - margins.top - margins.bottom};
    for (Control *child : VisibleChildren()) {
        FitChild(*child, inner);
    }
}

Vec2 CenterContainer::MinimumSize() const {
    Vec2 least{};
    for (const Control *child : VisibleChildren()) {
        const Vec2 own = child->CombinedMinimumSize();
        least = {std::max(least.x, own.x), std::max(least.y, own.y)};
    }
    return least;
}

void CenterContainer::LayoutChildren() {
    const Rect2 &box = GetRect();
    for (Control *child : VisibleChildren()) {
        const Vec2 least = child->CombinedMinimumSize();
        child->SetRect({box.x + (box.w - least.x) * 0.5f, box.y + (box.h - least.y) * 0.5f, least.x, least.y});
    }
}

Margins PanelContainer::Inset() const {
    const std::shared_ptr<const StyleBox> box = ThemeStyleBox("panel");
    return box ? box->content_margins : Margins{};
}

Vec2 PanelContainer::MinimumSize() const {
    const Margins inset = Inset();
    Vec2          least{};
    for (const Control *child : VisibleChildren()) {
        const Vec2 own = child->CombinedMinimumSize();
        least = {std::max(least.x, own.x), std::max(least.y, own.y)};
    }
    return {least.x + inset.left + inset.right, least.y + inset.top + inset.bottom};
}

void PanelContainer::Draw(Canvas &canvas, const Color &modulate) const {
    if (const std::shared_ptr<const StyleBox> box = ThemeStyleBox("panel")) {
        box->Draw(canvas, GetRect(), modulate);
    }
}

void PanelContainer::LayoutChildren() {
    const Margins inset = Inset();
    const Rect2  &box = GetRect();
    const Rect2   inner{box.x + inset.left, box.y + inset.top, box.w - inset.left - inset.right, box.h - inset.top - inset.bottom};
    for (Control *child : VisibleChildren()) {
        FitChild(*child, inner);
    }
}

Vec2 GridContainer::MinimumSize() const {
    const std::vector<Control *> children = VisibleChildren();
    const int                    cols = std::max(columns, 1);
    std::vector<float>           widths(static_cast<std::size_t>(cols), 0.0f);
    std::vector<float>           heights((children.size() + static_cast<std::size_t>(cols) - 1) / static_cast<std::size_t>(cols), 0.0f);
    for (std::size_t i = 0; i < children.size(); i++) {
        const Vec2 least = children[i]->CombinedMinimumSize();
        widths[i % static_cast<std::size_t>(cols)] = std::max(widths[i % static_cast<std::size_t>(cols)], least.x);
        heights[i / static_cast<std::size_t>(cols)] = std::max(heights[i / static_cast<std::size_t>(cols)], least.y);
    }
    const float h_sep = ThemeConstant("h_separation", 4.0f);
    const float v_sep = ThemeConstant("v_separation", 4.0f);
    float       w = 0.0f;
    float       h = 0.0f;
    for (float width : widths) {
        w += width;
    }
    for (float height : heights) {
        h += height;
    }
    const std::size_t used_cols = std::min<std::size_t>(children.size(), static_cast<std::size_t>(cols));
    if (used_cols > 1) {
        w += h_sep * static_cast<float>(used_cols - 1);
    }
    if (heights.size() > 1) {
        h += v_sep * static_cast<float>(heights.size() - 1);
    }
    return {w, h};
}

void GridContainer::LayoutChildren() {
    const std::vector<Control *> children = VisibleChildren();
    if (children.empty()) {
        return;
    }
    const auto         cols = static_cast<std::size_t>(std::max(columns, 1));
    const std::size_t  rows = (children.size() + cols - 1) / cols;
    std::vector<float> widths(cols, 0.0f);
    std::vector<float> heights(rows, 0.0f);
    std::vector<bool>  wide(cols, false);
    std::vector<bool>  tall(rows, false);
    for (std::size_t i = 0; i < children.size(); i++) {
        const Vec2 least = children[i]->CombinedMinimumSize();
        widths[i % cols] = std::max(widths[i % cols], least.x);
        heights[i / cols] = std::max(heights[i / cols], least.y);
        wide[i % cols] = wide[i % cols] || (children[i]->size_flags_horizontal & kSizeExpand);
        tall[i / cols] = tall[i / cols] || (children[i]->size_flags_vertical & kSizeExpand);
    }
    const float  h_sep = ThemeConstant("h_separation", 4.0f);
    const float  v_sep = ThemeConstant("v_separation", 4.0f);
    const Rect2 &box = GetRect();
    // Spare room shared evenly among the columns (rows) that expand.
    const auto share = [](std::vector<float> &sizes, const std::vector<bool> &expand, float available, float separation) {
        float used = separation * static_cast<float>(sizes.size() > 0 ? sizes.size() - 1 : 0);
        for (float size : sizes) {
            used += size;
        }
        const auto count = static_cast<float>(std::ranges::count(expand, true));
        if (count > 0.0f && available > used) {
            for (std::size_t i = 0; i < sizes.size(); i++) {
                if (expand[i]) {
                    sizes[i] += (available - used) / count;
                }
            }
        }
    };
    share(widths, wide, box.w, h_sep);
    share(heights, tall, box.h, v_sep);
    float y = box.y;
    for (std::size_t row = 0; row < rows; row++) {
        float x = box.x;
        for (std::size_t col = 0; col < cols; col++) {
            const std::size_t i = row * cols + col;
            if (i < children.size()) {
                FitChild(*children[i], {x, y, widths[col], heights[row]});
            }
            x += widths[col] + h_sep;
        }
        y += heights[row] + v_sep;
    }
}

} // namespace dc::ui::node
