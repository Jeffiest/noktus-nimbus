#pragma once

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <string_view>

#include "ui/node/root.hpp"
#include "ui/node/scene_document.hpp"
#include "ui/node/screen_values.hpp"

/**
 * One of the game's own screens (or a part of one) as the framework holds it (docs/UI_FRAMEWORK.md, "The game's screens"): its scene
 * document (`game:...`, shipped with the game) built once into a control tree that stays, every control named as the document names it,
 * kept to the values the screen's code publishes each time it draws. The game's code decides what the screen shows; the document decides
 * how, and where each piece stands.
 */
namespace dc::ui::node {

class GameScreen {
public:
    explicit GameScreen(std::string id);
    ~GameScreen();
    GameScreen(const GameScreen &) = delete;
    GameScreen &operator=(const GameScreen &) = delete;

    const std::string &Id() const { return m_id; }

    /** The values its document binds to, set by the screen's code before each draw. */
    ScreenValues &Values() { return m_values; }

    /**
     * Its tree, built from its document where that's still to do (or the document was read again), its controls found by their paths
     * from the document's root ("money_board/amount"); null where the document is missing, which is reported once.
     */
    Control *Tree();

    /** Kept to its values and laid out over the logical screen; false where it has no tree. */
    bool Update();

    /**
     * Where a control stands on the screen, by its path from the document's root, for the code that works out what's in it or points at it.
     * Where its document puts it, or the values it was last kept to; nothing at {0, 0} for none of that path, which is
     * reported once.
     */
    Rect2 PlaceOf(std::string_view path);

    /** Draws it on a canvas under a colour (the fades and tints of a tree it stands in), at the canvas's filter. */
    void Draw(Canvas &canvas, const Color &tree = {});

private:
    class NoActions;

    std::string                          m_id;
    std::shared_ptr<const SceneDocument> m_document;
    std::unique_ptr<NoActions>           m_actions;
    std::unique_ptr<Root>                m_root;
    Control                             *m_top = nullptr; /**< BuildScene's top, under m_root's content. */
    SceneBinds                           m_binds;
    ScreenValues                         m_values;
    int                                  m_language = -1; /**< The language its texts were made in. */
    bool                                 m_reported = false;
    std::set<std::string, std::less<>>   m_missing; /**< Paths asked for that its document has none of. */
};

} // namespace dc::ui::node
