#pragma once

#include "ui/menu_pointer.hpp"
#include "ui/node/root.hpp"

/**
 * A control tree run by the game (docs/UI_FRAMEWORK.md, "Running a tree"): each tick the pad's presses and the menu pointer go in, its
 * controls move on and it's laid out; it draws on the render canvas, and its themes' sounds play as the menus' sounds ("menu_cursor",
 * "menu_confirm", "menu_refuse").
 */
namespace dc::ui::node {

class GameRoot {
public:
    GameRoot();
    GameRoot(const GameRoot &) = delete;
    GameRoot &operator=(const GameRoot &) = delete;
    ~GameRoot();

    Root &Tree() { return m_root; }

    /** Its screen opened: the mouse becomes its pointer (buttons already held act only once let go). */
    void Open();

    /** Its screen closed: the pointer goes back to the pad once no mouse button is held. Call every tick until true. */
    bool Close();

    /** Another screen takes the mouse over from it (MenuPointer::Abandon): forgotten without handing it back to the pad. */
    void Abandon();

    /**
     * One tick: the pad's new presses go to the tree as actions (a direction, Cross Accept, Circle Cancel, Square Option, Triangle Extra,
     * L1 and R1), the pointer's motion, clicks (the right button as Cancel) and wheel as mouse input; then the tree moves on and is laid out.
     */
    void Tick();

    /** Draws the tree. */
    void Draw() const;

private:
    Root        m_root;
    MenuPointer m_pointer;
};

/** Plays one of the game's sounds by a theme's name for it; false for a name it doesn't know. */
bool PlayGameSound(std::string_view name);

} // namespace dc::ui::node
