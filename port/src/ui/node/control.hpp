#pragma once

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ui/node/canvas.hpp"
#include "ui/node/signal.hpp"
#include "ui/node/theme.hpp"
#include "ui/node/types.hpp"

/**
 * The control tree (docs/UI_FRAMEWORK.md, "Controls", after Godot's Control): every piece of the UI is a control with a place, a look and
 * children. A tree is laid out, takes input and draws, top down, under a Root.
 */
namespace dc::ui::node {

class Root;

/** A pad or keyboard action a screen reacts to, as the game's menus read them. */
enum class Action : std::uint8_t {
    Up,
    Down,
    Left,
    Right,
    Accept,    /**< Cross. */
    Cancel,    /**< Circle. */
    Option,    /**< Square. */
    Extra,     /**< Triangle. */
    PageLeft,  /**< L1. */
    PageRight, /**< R1. */
};

/** One piece of input, as the root hands it down: an action pressed or let go, or the mouse moving, clicking or turning its wheel. */
struct InputEvent {
    enum class Kind : std::uint8_t {
        Action,
        MouseMotion,
        MouseButton,
        MouseWheel,
    };

    Kind   kind = Kind::Action;
    Action action = Action::Accept;
    bool   pressed = true;    /**< An action or button going down (else up). */
    bool   repeat = false;    /**< A held action repeating. */
    Vec2   position{};        /**< The mouse, in logical pixels. */
    int    button = 1;        /**< 1 left, 2 right, 3 middle. */
    float  wheel = 0.0f;      /**< Steps, up positive. */

    static InputEvent Press(Action action) { return {.kind = Kind::Action, .action = action}; }
    static InputEvent Motion(Vec2 at) { return {.kind = Kind::MouseMotion, .position = at}; }
    static InputEvent Click(Vec2 at, int button = 1, bool down = true) {
        return {.kind = Kind::MouseButton, .pressed = down, .position = at, .button = button};
    }
};

/** Where a control's edges sit in its parent: each a share of the parent's width or height (0 left or top, 1 right or bottom). */
struct Anchors {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;

    constexpr bool operator==(const Anchors &) const = default;
};

/**
 * Which way a control grows when its minimum size is more than its anchors and offsets give it (Godot's grow direction): from the edge its
 * anchors hold it at (Auto: the right or bottom anchored at 1 grows back, one anchored in the middle both ways, any other forward), toward
 * the start, toward the end, or both ways from the middle. A label placed by a point grows Begin to stand right-aligned on it, Both centred.
 */
enum class GrowDirection : std::uint8_t { Auto, Begin, End, Both };

/** Common anchors (Godot's layout presets). */
enum class LayoutPreset : std::uint8_t {
    TopLeft,
    TopRight,
    BottomLeft,
    BottomRight,
    CenterTop,
    CenterBottom,
    CenterLeft,
    CenterRight,
    Center,
    FullRect,
    TopWide,
    BottomWide,
    LeftWide,
    RightWide,
};

/**
 * A piece of the UI. Its rectangle is its anchors in its parent's (shares of it) moved by its offsets (pixels), at least its minimum size;
 * a container places its children itself, by their minimum sizes and size flags. It draws itself, then its children in order, each over the
 * last, faded and tinted by its own and its parents' modulate.
 */
class Control {
public:
    Control();
    virtual ~Control();
    Control(const Control &) = delete;
    Control &operator=(const Control &) = delete;

    // ---- The tree ----

    const std::string &Name() const { return m_name; }
    void               SetName(std::string name) { m_name = std::move(name); }
    Control           *Parent() const { return m_parent; }
    std::size_t        ChildCount() const { return m_children.size(); }
    Control           &Child(std::size_t index) const { return *m_children[index]; }

    /** Adds a child, last (drawn over the others); returns it. */
    Control &AddChild(std::unique_ptr<Control> child);

    /** Makes a child of this type with these arguments and adds it. */
    template <typename T, typename... Args>
    T &Add(Args &&...args) {
        return static_cast<T &>(AddChild(std::make_unique<T>(std::forward<Args>(args)...)));
    }

    /**
     * Takes a child out of the tree and hands it back; null for a control that isn't a child. A control taken out from one of its own
     * signals, or while the root is handing input down or moving the tree on, must outlive that call: QueueFree it instead.
     */
    std::unique_ptr<Control> RemoveChild(Control &child);

    /**
     * Frees it, and what's under it, once its root has finished the call it's in (input, a tick, laying out or a focus change; Godot's
     * queue_free): safe from its own signals and from Process. It's no longer drawn, found by the mouse or given focus meanwhile. Without a
     * parent (a root's own content, a control in no tree) it does nothing.
     */
    void QueueFree();

    /** Whether QueueFree was called on it. */
    bool IsQueuedForDeletion() const { return m_queued_free; }

    /** A descendant by its names from here, "a/b/c"; null for none. */
    Control *FindChild(std::string_view path) const;

    template <typename T>
    T *Find(std::string_view path) const {
        return dynamic_cast<T *>(FindChild(path));
    }

    /** The root the tree is under; null outside one. */
    Root *GetRoot() const { return m_root; }

    // ---- Layout ----

    Anchors      anchors{};
    Margins      offsets{};             /**< Each edge's distance from its anchor, in pixels (right and bottom from theirs, so negative inward). */
    Vec2         custom_minimum_size{}; /**< At least this size, whatever its content needs. */
    std::uint8_t size_flags_horizontal = kSizeFill;
    std::uint8_t size_flags_vertical = kSizeFill;
    float        stretch_ratio = 1.0f; /**< Its share of a container's spare room against other expanding children's. */
    GrowDirection grow_horizontal = GrowDirection::Auto;
    GrowDirection grow_vertical = GrowDirection::Auto;

    /** Sets anchors (and, keeping its size, offsets) to a preset. */
    void SetAnchorsPreset(LayoutPreset preset);

    /** Anchors it at its parent's top left, `position` from there and `size` big. */
    void SetPlace(Vec2 position, Vec2 size);

    /** The size its content needs (text, a picture, its children), before custom_minimum_size. */
    virtual Vec2 MinimumSize() const { return {}; }

    /** The least it can be: its content's needs and custom_minimum_size, each way the larger. */
    Vec2 CombinedMinimumSize() const;

    /** Its rectangle on the screen, as its last layout placed it. */
    const Rect2 &GetRect() const { return m_rect; }

    /** Places it (a container does, or the root); emits `resized` when its size changes. */
    void SetRect(const Rect2 &rect);

    /** Places its children, then theirs, and so on down. */
    void UpdateLayout();

    // ---- Appearance ----

    bool  visible = true;
    Color modulate{};       /**< Multiplies it and everything under it. */
    Color self_modulate{};  /**< Multiplies it alone. */
    bool  clip_contents = false; /**< Whether its children are clipped to its rectangle. */
    /** How its pictures and its children's are sampled; none for its parent's (the canvas's own at the top). */
    std::optional<TextureFilter> texture_filter;

    /** Whether it and every parent are visible. */
    bool IsVisibleInTree() const;

    /** Draws it and its children, each child over the last, under its parents' modulate. */
    void DrawTree(Canvas &canvas, const Color &parent_modulate = {}) const;

    // ---- Theme ----

    std::shared_ptr<const Theme> theme;  /**< Looks it and its children take before their parents' theme. */
    std::string                  theme_type_variation; /**< A theme type looked up in place of its own (a "TitleRow" label). */

    /** The type its looks are found under ("Label", "Button"). */
    virtual std::string_view ThemeType() const { return "Control"; }

    Color                           ThemeColor(std::string_view name, const Color &fallback = {}) const;
    float                           ThemeConstant(std::string_view name, float fallback = 0.0f) const;
    std::shared_ptr<const Font>     ThemeFont(std::string_view name) const;
    float                           ThemeFontSize(std::string_view name, float fallback = 1.0f) const;
    std::shared_ptr<const StyleBox> ThemeStyleBox(std::string_view name) const;
    std::optional<std::string>      ThemeSound(std::string_view name) const;

    /** Plays the sound its theme names `name`, through its root's `sound`; nothing where the theme names none. */
    void PlayThemeSound(std::string_view name) const;

    /** Its own looks, over its theme's (Godot's theme overrides). */
    Theme &Overrides() { return m_overrides; }

    // ---- Input and focus ----

    MouseFilter mouse_filter = MouseFilter::Stop;
    FocusMode   focus_mode = FocusMode::None;
    /** Where Up, Down, Left and Right move focus from it, by path from it ("../Next"); empty: the nearest focusable control that way. */
    std::array<std::string, 4> focus_neighbors{};

    bool HasFocus() const;
    void GrabFocus();

    /**
     * Input for it: an action while it has focus, or the mouse over it. True if it took it; else the event goes on to its parent (and an action
     * unused by every control moves focus, Up, Down, Left or Right).
     */
    virtual bool GuiInput(const InputEvent &event);

    /**
     * Called as it draws, after its own Draw and before its children, with the canvas and its modulate (Godot's draw signal): drawing of a
     * screen's own, such as one of retail's that has no control, in its place among the tree's.
     */
    mutable Signal<Canvas &, const Color &> draw;

    /** Called once a game tick after Process, for a screen's own per-tick work on it (a label's text kept to a value). */
    Signal<> process;

    Signal<> focus_entered;
    Signal<> focus_exited;
    Signal<> mouse_entered;
    Signal<> mouse_exited;
    Signal<> resized;

protected:
    /** Draws itself under `modulate` (its parents', its own and its self_modulate), before its children. */
    virtual void Draw(Canvas &canvas, const Color &modulate) const;

    /** Draws over its children, outside its clip (a list's cursor and scroll bar over its rows). */
    virtual void DrawOver(Canvas &canvas, const Color &modulate) const;

    /** Moves on one game tick (an animation, a cursor sliding); called for every visible control, parents first. It may add children; to take one out, QueueFree it. */
    virtual void Process() {}

    /** Places its children: by default each by its anchors and offsets within its rectangle. Containers place them otherwise. */
    virtual void LayoutChildren();

private:
    friend class Root;

    void ProcessTree();
    void FreeQueued();

    void SetRootInTree(Root *root);
    template <typename T, typename Get>
    T LookUp(Get get) const;

    std::string                            m_name;
    Control                               *m_parent = nullptr;
    Root                                  *m_root = nullptr;
    std::vector<std::unique_ptr<Control>>  m_children;
    Rect2                                  m_rect{};
    bool                                   m_queued_free = false;
    Theme                                  m_overrides;
};

} // namespace dc::ui::node
