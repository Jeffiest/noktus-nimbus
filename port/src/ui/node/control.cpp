#include "ui/node/control.hpp"

#include <algorithm>

#include "ui/node/root.hpp"

namespace dc::ui::node {

Control::Control() = default;

Control::~Control() {
    if (m_root != nullptr) {
        m_root->Forget(*this);
    }
}

Control &Control::AddChild(std::unique_ptr<Control> child) {
    Control &added = *child;
    added.m_parent = this;
    added.SetRootInTree(m_root);
    m_children.push_back(std::move(child));
    return added;
}

std::unique_ptr<Control> Control::RemoveChild(Control &child) {
    const auto found = std::ranges::find_if(m_children, [&](const std::unique_ptr<Control> &own) { return own.get() == &child; });
    if (found == m_children.end()) {
        return nullptr;
    }
    std::unique_ptr<Control> removed = std::move(*found);
    m_children.erase(found);
    if (m_root != nullptr) {
        m_root->Forget(*removed);
    }
    removed->m_parent = nullptr;
    removed->SetRootInTree(nullptr);
    return removed;
}

Control *Control::FindChild(std::string_view path) const {
    const Control *at = this;
    while (!path.empty() && at != nullptr) {
        const std::size_t      slash = path.find('/');
        const std::string_view name = path.substr(0, slash);
        path = slash == std::string_view::npos ? std::string_view{} : path.substr(slash + 1);
        if (name.empty() || name == ".") {
            continue;
        }
        if (name == "..") {
            at = at->m_parent;
            continue;
        }
        const auto found = std::ranges::find_if(at->m_children, [&](const std::unique_ptr<Control> &child) { return child->m_name == name; });
        at = found != at->m_children.end() ? found->get() : nullptr;
    }
    return const_cast<Control *>(at);
}

void Control::SetRootInTree(Root *root) {
    m_root = root;
    for (const std::unique_ptr<Control> &child : m_children) {
        child->SetRootInTree(root);
    }
}

void Control::SetAnchorsPreset(LayoutPreset preset) {
    switch (preset) {
        case LayoutPreset::TopLeft: anchors = {0.0f, 0.0f, 0.0f, 0.0f}; break;
        case LayoutPreset::TopRight: anchors = {1.0f, 0.0f, 1.0f, 0.0f}; break;
        case LayoutPreset::BottomLeft: anchors = {0.0f, 1.0f, 0.0f, 1.0f}; break;
        case LayoutPreset::BottomRight: anchors = {1.0f, 1.0f, 1.0f, 1.0f}; break;
        case LayoutPreset::CenterTop: anchors = {0.5f, 0.0f, 0.5f, 0.0f}; break;
        case LayoutPreset::CenterBottom: anchors = {0.5f, 1.0f, 0.5f, 1.0f}; break;
        case LayoutPreset::CenterLeft: anchors = {0.0f, 0.5f, 0.0f, 0.5f}; break;
        case LayoutPreset::CenterRight: anchors = {1.0f, 0.5f, 1.0f, 0.5f}; break;
        case LayoutPreset::Center: anchors = {0.5f, 0.5f, 0.5f, 0.5f}; break;
        case LayoutPreset::FullRect: anchors = {0.0f, 0.0f, 1.0f, 1.0f}; break;
        case LayoutPreset::TopWide: anchors = {0.0f, 0.0f, 1.0f, 0.0f}; break;
        case LayoutPreset::BottomWide: anchors = {0.0f, 1.0f, 1.0f, 1.0f}; break;
        case LayoutPreset::LeftWide: anchors = {0.0f, 0.0f, 0.0f, 1.0f}; break;
        case LayoutPreset::RightWide: anchors = {1.0f, 0.0f, 1.0f, 1.0f}; break;
    }
    // Its size kept about its anchors: a point anchor (left == right) centres it there where the preset is centred that way.
    const Vec2 size = CombinedMinimumSize();
    const auto place = [](float anchor_low, float anchor_high, float extent, float &low, float &high) {
        if (anchor_low != anchor_high) {
            low = 0.0f;
            high = 0.0f;
        } else if (anchor_low == 0.5f) {
            low = -extent * 0.5f;
            high = extent * 0.5f;
        } else if (anchor_low == 1.0f) {
            low = -extent;
            high = 0.0f;
        } else {
            low = 0.0f;
            high = extent;
        }
    };
    place(anchors.left, anchors.right, size.x, offsets.left, offsets.right);
    place(anchors.top, anchors.bottom, size.y, offsets.top, offsets.bottom);
}

void Control::SetPlace(Vec2 position, Vec2 size) {
    anchors = {};
    offsets = {position.x, position.y, position.x + size.x, position.y + size.y};
}

Vec2 Control::CombinedMinimumSize() const {
    const Vec2 own = MinimumSize();
    return {std::max(own.x, custom_minimum_size.x), std::max(own.y, custom_minimum_size.y)};
}

void Control::SetRect(const Rect2 &rect) {
    const bool resizing = rect.w != m_rect.w || rect.h != m_rect.h;
    m_rect = rect;
    if (resizing) {
        resized.Emit();
    }
}

void Control::UpdateLayout() {
    LayoutChildren();
    for (const std::unique_ptr<Control> &child : m_children) {
        child->UpdateLayout();
    }
}

void Control::LayoutChildren() {
    for (const std::unique_ptr<Control> &child : m_children) {
        const Anchors &a = child->anchors;
        const Margins &o = child->offsets;
        float          left = m_rect.x + m_rect.w * a.left + o.left;
        float          top = m_rect.y + m_rect.h * a.top + o.top;
        float          right = m_rect.x + m_rect.w * a.right + o.right;
        float          bottom = m_rect.y + m_rect.h * a.bottom + o.bottom;
        // Never smaller than its minimum: grown from the edge its anchors hold it at (both ways from the middle for a centred one).
        const Vec2 least = child->CombinedMinimumSize();
        const auto grow = [](float &low, float &high, float least_extent, float anchor_low, float anchor_high, GrowDirection direction) {
            const float lack = least_extent - (high - low);
            if (lack <= 0.0f) {
                return;
            }
            if (direction == GrowDirection::Auto) {
                direction = anchor_low == anchor_high && anchor_low == 1.0f   ? GrowDirection::Begin
                            : anchor_low == anchor_high && anchor_low == 0.5f ? GrowDirection::Both
                                                                              : GrowDirection::End;
            }
            if (direction == GrowDirection::Begin) {
                low -= lack;
            } else if (direction == GrowDirection::Both) {
                low -= lack * 0.5f;
                high += lack * 0.5f;
            } else {
                high += lack;
            }
        };
        grow(left, right, least.x, a.left, a.right, child->grow_horizontal);
        grow(top, bottom, least.y, a.top, a.bottom, child->grow_vertical);
        child->SetRect({left, top, right - left, bottom - top});
    }
}

bool Control::IsVisibleInTree() const {
    for (const Control *at = this; at != nullptr; at = at->m_parent) {
        if (!at->visible || at->m_queued_free) {
            return false;
        }
    }
    return true;
}

void Control::DrawTree(Canvas &canvas, const Color &parent_modulate) const {
    if (!visible || m_queued_free) {
        return;
    }
    const Color tree = parent_modulate * modulate;
    if (tree.a <= 0.0f) {
        return;
    }
    const TextureFilter outer = canvas.filter;
    canvas.filter = texture_filter.value_or(outer);
    Draw(canvas, tree * self_modulate);
    if (draw.Connected()) {
        draw.Emit(canvas, tree * self_modulate);
    }
    if (!m_children.empty()) {
        if (clip_contents) {
            canvas.PushClip(m_rect);
        }
        for (const std::unique_ptr<Control> &child : m_children) {
            child->DrawTree(canvas, tree);
        }
        if (clip_contents) {
            canvas.PopClip();
        }
    }
    DrawOver(canvas, tree * self_modulate);
    canvas.filter = outer;
}

void Control::Draw(Canvas &, const Color &) const {}

void Control::DrawOver(Canvas &, const Color &) const {}

void Control::QueueFree() {
    // The root's own content goes only with the root; a control in no tree, with its parent or its owner.
    if (m_parent == nullptr) {
        return;
    }
    m_queued_free = true;
    if (m_root != nullptr) {
        m_root->Forget(*this);
        m_root->m_free_pending = true;
    }
}

void Control::FreeQueued() {
    std::erase_if(m_children, [&](std::unique_ptr<Control> &child) {
        if (!child->m_queued_free) {
            return false;
        }
        if (m_root != nullptr) {
            m_root->Forget(*child);
        }
        child->m_parent = nullptr;
        child->SetRootInTree(nullptr);
        return true;
    });
    for (const std::unique_ptr<Control> &child : m_children) {
        child->FreeQueued();
    }
}

void Control::ProcessTree() {
    if (!visible || m_queued_free) {
        return;
    }
    Process();
    if (process.Connected()) {
        process.Emit();
    }
    // By index: a control's Process may add children (not remove them).
    for (std::size_t i = 0; i < m_children.size(); i++) {
        m_children[i]->ProcessTree();
    }
}

bool Control::GuiInput(const InputEvent &) {
    return false;
}

bool Control::HasFocus() const {
    return m_root != nullptr && m_root->Focused() == this;
}

void Control::GrabFocus() {
    if (m_root != nullptr && focus_mode != FocusMode::None && IsVisibleInTree()) {
        m_root->SetFocus(this);
    }
}

// A look from its own overrides, then each theme up the tree, then the default theme; under its type variation first, then its own type.
template <typename T, typename Get>
T Control::LookUp(Get get) const {
    std::array<std::string_view, 2> types = {theme_type_variation, ThemeType()};
    for (const std::string_view type : types) {
        if (type.empty()) {
            continue;
        }
        if (T found = get(m_overrides, type)) {
            return found;
        }
        for (const Control *at = this; at != nullptr; at = at->m_parent) {
            if (at->theme) {
                if (T found = get(*at->theme, type)) {
                    return found;
                }
            }
        }
        if (T found = get(*DefaultTheme(), type)) {
            return found;
        }
    }
    return T{};
}

Color Control::ThemeColor(std::string_view name, const Color &fallback) const {
    return LookUp<std::optional<Color>>([&](const Theme &t, std::string_view type) { return t.GetColor(type, name); }).value_or(fallback);
}

float Control::ThemeConstant(std::string_view name, float fallback) const {
    return LookUp<std::optional<float>>([&](const Theme &t, std::string_view type) { return t.GetConstant(type, name); }).value_or(fallback);
}

void Control::PlayThemeSound(std::string_view name) const {
    if (m_root == nullptr) {
        return;
    }
    if (const std::optional<std::string> found = ThemeSound(name)) {
        m_root->sound.Emit(*found);
    }
}

std::shared_ptr<const Font> Control::ThemeFont(std::string_view name) const {
    return LookUp<std::shared_ptr<const Font>>([&](const Theme &t, std::string_view type) { return t.GetFont(type, name); });
}

float Control::ThemeFontSize(std::string_view name, float fallback) const {
    return LookUp<std::optional<float>>([&](const Theme &t, std::string_view type) { return t.GetFontSize(type, name); }).value_or(fallback);
}

std::shared_ptr<const StyleBox> Control::ThemeStyleBox(std::string_view name) const {
    return LookUp<std::shared_ptr<const StyleBox>>([&](const Theme &t, std::string_view type) { return t.GetStyleBox(type, name); });
}

std::optional<std::string> Control::ThemeSound(std::string_view name) const {
    return LookUp<std::optional<std::string>>([&](const Theme &t, std::string_view type) { return t.GetSound(type, name); });
}

} // namespace dc::ui::node
