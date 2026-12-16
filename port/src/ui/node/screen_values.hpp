#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

#include "ui/node/canvas.hpp"
#include "ui/node/types.hpp"

/**
 * The live values one of the game's screens publishes for its scene document (docs/UI_FRAMEWORK.md, "The game's screens"): what a
 * document's `bind` names. The screen's code sets them as it draws, in the framework's units (alpha 0 to 1, positions in the logical
 * screen's pixels), and the scene's controls take them by name. A value inside a repeated part is named under the repeat and its index
 * ("slots.0.item"); one inside a part a scene places under the part's values name ("money.amount").
 */
namespace dc::ui::node {

/**
 * A step of the game's own drawing at a control's place (a 3D model, a message window not yet moved), run as the control draws. Values
 * stay until they're set again or cleared, so one must not hold a local by reference.
 */
using ScreenStep = std::function<void(Canvas &, const Color &)>;

using ScreenValue = std::variant<std::monostate, double, bool, std::string, Vec2, Rect2, Color, TextureRef, ScreenStep, std::vector<MapTile>>;

class ScreenValues {
public:
    void Set(std::string_view name, ScreenValue value) {
        const auto found = m_values.find(name);
        if (found != m_values.end()) {
            found->second = std::move(value);
        } else {
            m_values.emplace(std::string(name), std::move(value));
        }
    }

    /** The value by its name; null for one never set. */
    const ScreenValue *Get(std::string_view name) const {
        const auto found = m_values.find(name);
        return found != m_values.end() ? &found->second : nullptr;
    }

    /** Forgets every value, for a screen that sets them all again each draw. */
    void Clear() { m_values.clear(); }

private:
    struct Hash {
        using is_transparent = void;
        std::size_t operator()(std::string_view name) const { return std::hash<std::string_view>{}(name); }
    };
    std::unordered_map<std::string, ScreenValue, Hash, std::equal_to<>> m_values;
};

/** The bindings a scene's controls were built with, kept to a screen's values each time it's applied. */
class SceneBinds {
public:
    using Bind = std::function<void(const ScreenValues &)>;

    void Add(Bind bind) { m_binds.push_back(std::move(bind)); }

    void Apply(const ScreenValues &values) const {
        for (const Bind &bind : m_binds) {
            bind(values);
        }
    }

    std::size_t Size() const { return m_binds.size(); }

private:
    std::vector<Bind> m_binds;
};

} // namespace dc::ui::node
