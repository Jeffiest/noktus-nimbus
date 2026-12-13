#include "ui/node/root.hpp"

#include <cmath>
#include <functional>
#include <limits>
#include <optional>
#include <vector>

namespace dc::ui::node {

namespace {

// Whether `control` is `ancestor` or lies under it.
bool Within(const Control *control, const Control &ancestor) {
    for (; control != nullptr; control = control->Parent()) {
        if (control == &ancestor) {
            return true;
        }
    }
    return false;
}

// The deepest control under `point` from `control` down, the last child first (drawn over the others), within the clip its parents set.
Control *Hit(Control &control, Vec2 point, const Rect2 &clip) {
    if (!control.visible || control.IsQueuedForDeletion() || !clip.Contains(point)) {
        return nullptr;
    }
    const Rect2 inner = control.clip_contents ? clip.Intersect(control.GetRect()) : clip;
    for (std::size_t i = control.ChildCount(); i-- > 0;) {
        if (Control *found = Hit(control.Child(i), point, inner)) {
            return found;
        }
    }
    if (control.mouse_filter != MouseFilter::Ignore && control.GetRect().Contains(point)) {
        return &control;
    }
    return nullptr;
}

// Every visible control that takes focus from the pad, from `control` down.
void Focusable(const Control &control, std::vector<const Control *> &out) {
    if (!control.visible || control.IsQueuedForDeletion()) {
        return;
    }
    if (control.focus_mode == FocusMode::All) {
        out.push_back(&control);
    }
    for (std::size_t i = 0; i < control.ChildCount(); i++) {
        Focusable(control.Child(i), out);
    }
}

std::optional<Direction> DirectionOf(Action action) {
    switch (action) {
        case Action::Up: return Direction::Up;
        case Action::Down: return Direction::Down;
        case Action::Left: return Direction::Left;
        case Action::Right: return Direction::Right;
        default: return std::nullopt;
    }
}

} // namespace

Root::Root() : m_content(std::make_unique<Control>()) {
    m_content->SetName("root");
    m_content->mouse_filter = MouseFilter::Ignore;
    m_content->SetAnchorsPreset(LayoutPreset::FullRect);
    m_content->SetRootInTree(this);
}

Root::~Root() {
    m_focus = nullptr;
    m_hover = nullptr;
    m_capture = nullptr;
    m_content->SetRootInTree(nullptr);
    m_content.reset();
}

void Root::Layout(const Rect2 &screen) {
    const Busy busy(*this);
    m_content->SetRect(screen);
    m_content->UpdateLayout();
}

void Root::Draw(Canvas &canvas) const {
    m_content->DrawTree(canvas);
}

void Root::SetFocus(Control *control) {
    if (control != nullptr && control->IsQueuedForDeletion()) {
        control = nullptr;
    }
    if (control == m_focus) {
        return;
    }
    const Busy busy(*this);
    Control   *was = m_focus;
    m_focus = control;
    if (was != nullptr) {
        was->focus_exited.Emit();
    }
    // Unless focus_exited took the new control out of the tree (or gave focus elsewhere).
    if (control != nullptr && m_focus == control) {
        control->focus_entered.Emit();
    }
}

Control *Root::ControlAt(Vec2 point) const {
    constexpr float kFar = std::numeric_limits<float>::max() / 4.0f;
    return Hit(*m_content, point, {-kFar, -kFar, 2.0f * kFar, 2.0f * kFar});
}

Control *Root::FocusNeighbour(const Control &from, Direction direction) const {
    const std::string &named = from.focus_neighbors[static_cast<std::size_t>(direction)];
    if (!named.empty()) {
        Control *found = from.FindChild(named);
        return found != nullptr && found->IsVisibleInTree() && found->focus_mode != FocusMode::None ? found : nullptr;
    }
    std::vector<const Control *> candidates;
    Focusable(*m_content, candidates);
    const Vec2 origin = from.GetRect().Centre();
    const Vec2 way = direction == Direction::Up     ? Vec2{0.0f, -1.0f}
                     : direction == Direction::Down ? Vec2{0.0f, 1.0f}
                     : direction == Direction::Left ? Vec2{-1.0f, 0.0f}
                                                    : Vec2{1.0f, 0.0f};
    const Control *best = nullptr;
    float          best_score = std::numeric_limits<float>::max();
    for (const Control *candidate : candidates) {
        if (candidate == &from) {
            continue;
        }
        const Vec2  centre = candidate->GetRect().Centre();
        const float along = (centre.x - origin.x) * way.x + (centre.y - origin.y) * way.y;
        if (along <= 0.5f) {
            continue;
        }
        const float across = std::abs((centre.x - origin.x) * way.y - (centre.y - origin.y) * way.x);
        const float score = along + 3.0f * across;
        if (score < best_score) {
            best_score = score;
            best = candidate;
        }
    }
    return const_cast<Control *>(best);
}

void Root::Process() {
    const Busy busy(*this);
    m_content->ProcessTree();
}

void Root::FreeQueued() {
    if (m_free_pending) {
        m_free_pending = false;
        m_content->FreeQueued();
    }
}

bool Root::Input(const InputEvent &event) {
    const Busy busy(*this);
    if (event.kind == InputEvent::Kind::Action) {
        // Up from the focus while each control lets it go; a control that moved focus or left the tree ends the walk.
        Control *const focus = m_focus;
        for (Control *at = focus; at != nullptr; at = at->Parent()) {
            if (at->GuiInput(event)) {
                return true;
            }
            if (m_focus != focus) {
                return true;
            }
        }
        if (const std::optional<Direction> direction = DirectionOf(event.action); direction && event.pressed && m_focus != nullptr) {
            if (Control *next = FocusNeighbour(*m_focus, *direction)) {
                SetFocus(next);
                return true;
            }
        }
        unhandled_input.Emit(event);
        return false;
    }

    // A button let go goes to the control its press went to, wherever the mouse is now.
    if (event.kind == InputEvent::Kind::MouseButton && !event.pressed && m_capture != nullptr) {
        Control *captured = m_capture;
        m_capture = nullptr;
        captured->GuiInput(event);
        return true;
    }

    Control *under = ControlAt(event.position);
    if (under != m_hover) {
        Control *was = m_hover;
        m_hover = under;
        if (was != nullptr) {
            was->mouse_exited.Emit();
        }
        if (under != nullptr && m_hover == under) {
            under->mouse_entered.Emit();
        }
        // The signals may have taken it out of the tree.
        under = m_hover;
    }
    if (event.kind == InputEvent::Kind::MouseButton && event.pressed && under != nullptr && under->focus_mode != FocusMode::None) {
        SetFocus(under);
        under = m_hover;
    }
    // Under the mouse first, then up the tree while each control lets it pass; the wheel goes on past a control that doesn't use it, to the
    // list or scroll container it sits in. A press captures the mouse for its release before the control hears it, so a control that frees
    // itself on the press is let go of (Forget).
    const bool press = event.kind == InputEvent::Kind::MouseButton && event.pressed;
    for (Control *at = under; at != nullptr; at = at->Parent()) {
        if (at->mouse_filter == MouseFilter::Ignore) {
            continue;
        }
        if (press) {
            m_capture = at;
        }
        if (at->GuiInput(event) || (at->mouse_filter == MouseFilter::Stop && event.kind != InputEvent::Kind::MouseWheel)) {
            return true;
        }
        if (m_hover != under) {
            // The control left the tree, or took something over it out.
            if (press) {
                m_capture = nullptr;
            }
            return true;
        }
        if (press) {
            m_capture = nullptr;
        }
    }
    unhandled_input.Emit(event);
    return false;
}

void Root::Forget(const Control &control) {
    if (m_focus != nullptr && Within(m_focus, control)) {
        m_focus = nullptr;
    }
    if (m_hover != nullptr && Within(m_hover, control)) {
        m_hover = nullptr;
    }
    if (m_capture != nullptr && Within(m_capture, control)) {
        m_capture = nullptr;
    }
}

} // namespace dc::ui::node
