#pragma once

#include "ui/node/control.hpp"

/**
 * The top of a control tree (Godot's Viewport): it holds the tree, lays it out on the screen, draws it, and hands input down: actions to the
 * control with focus, the mouse to the control under it, focus moved by Up, Down, Left and Right where no control took them.
 */
namespace dc::ui::node {

/** Up, Down, Left, Right: an index into Control::focus_neighbors. */
enum class Direction : std::uint8_t {
    Up,
    Down,
    Left,
    Right,
};

class Root {
public:
    Root();
    ~Root();
    Root(const Root &) = delete;
    Root &operator=(const Root &) = delete;

    /** The tree's top control, the whole screen; screens add theirs under it. */
    Control &Content() { return *m_content; }
    const Control &Content() const { return *m_content; }

    /** Lays the tree out over `screen` (the 640x480 logical screen by default). */
    void Layout(const Rect2 &screen = {0.0f, 0.0f, 640.0f, 480.0f});

    /** Moves the tree on one game tick (Control::Process). */
    void Process();

    /** Draws the tree. */
    void Draw(Canvas &canvas) const;

    /**
     * Hands one piece of input down the tree; true if a control took it (or focus moved). A mouse button's release goes to the control its
     * press went to, wherever the mouse is.
     */
    bool Input(const InputEvent &event);

    /** The control with focus; null for none. */
    Control *Focused() const { return m_focus; }

    /** Gives a control focus (null: none), emitting focus_exited on the one losing it and focus_entered on the one gaining it. */
    void SetFocus(Control *control);

    /** The control the mouse is over; null for none. */
    Control *Hovered() const { return m_hover; }

    /** The top-most visible control under a point that the mouse doesn't ignore; null for none. */
    Control *ControlAt(Vec2 point) const;

    /**
     * The control focus moves to from `from`, that way: its focus neighbour where it names one, else the nearest visible control that takes
     * focus from the pad whose middle lies that way (distance along the way, and three times the distance across it, as near as can be).
     */
    Control *FocusNeighbour(const Control &from, Direction direction) const;

    /** Called with the input no control took: a screen's own handling of Cancel and the like. */
    Signal<const InputEvent &> unhandled_input;

    /** Called with a sound a control's theme names for something it did (a cursor moving, a button pressed): the game plays it. */
    Signal<std::string_view> sound;

private:
    friend class Control;

    /** A control leaving the tree: focus, hover and the mouse's capture let go of it and anything under it. */
    void Forget(const Control &control);

    /** Frees the controls QueueFree'd, once nothing is handing input down or moving the tree on. */
    void FreeQueued();

    /** Counts the input and ticks being handled, so freeing waits for the outermost. */
    struct Busy {
        explicit Busy(Root &root) : root(root) { root.m_busy++; }
        ~Busy() {
            if (--root.m_busy == 0) {
                root.FreeQueued();
            }
        }
        Busy(const Busy &) = delete;
        Busy &operator=(const Busy &) = delete;
        Root &root;
    };

    std::unique_ptr<Control> m_content;
    Control                 *m_focus = nullptr;
    Control                 *m_hover = nullptr;
    Control                 *m_capture = nullptr; /**< The control a mouse button's press went to, which its release goes to. */
    int                      m_busy = 0;
    bool                     m_free_pending = false;
};

} // namespace dc::ui::node
