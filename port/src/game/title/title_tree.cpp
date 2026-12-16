#include "title/title_tree.hpp"

#include <map>
#include <memory>
#include <string>
#include <type_traits>

#include "menu_tree.hpp"

namespace dc::game {

namespace {

// The title's scenes, each made when it's first drawn.
ui::node::GameScreen &TitleScene(std::string_view id) {
    static std::map<std::string, std::unique_ptr<ui::node::GameScreen>, std::less<>> screens;
    auto                                                                             found = screens.find(id);
    if (found == screens.end()) {
        found = screens.emplace(std::string(id), std::make_unique<ui::node::GameScreen>(std::string(id))).first;
    }
    return *found->second;
}

ui::node::ScreenValue Value(const TitleValue &given) {
    return std::visit(
        [](const auto &value) -> ui::node::ScreenValue {
            using T = std::remove_cvref_t<decltype(value)>;
            if constexpr (std::is_same_v<T, TitleAlpha>) {
                return static_cast<double>(MenuAlpha(static_cast<u8>(value.alpha)));
            } else if constexpr (std::is_same_v<T, int>) {
                return static_cast<double>(value);
            } else if constexpr (std::is_same_v<T, TitlePlace>) {
                return ui::node::Vec2{static_cast<float>(value.x), static_cast<float>(value.y)};
            } else if constexpr (std::is_same_v<T, CRect<int>>) {
                return ui::node::Rect2{static_cast<float>(value.x), static_cast<float>(value.y), static_cast<float>(value.w), static_cast<float>(value.h)};
            } else if constexpr (std::is_same_v<T, CTexture *>) {
                return ui::node::GamePicture(value);
            } else {
                return value;
            }
        },
        given.value);
}

} // namespace

void SetTitleValues(std::string_view id, std::initializer_list<TitleValue> values) {
    ui::node::ScreenValues &scene = TitleScene(id).Values();
    for (const TitleValue &value : values) {
        scene.Set(value.name, Value(value));
    }
}

void DrawTitleScene(std::string_view id, std::initializer_list<TitleValue> values) {
    SetTitleValues(id, values);
    DrawGameScreen(TitleScene(id));
}

} // namespace dc::game
