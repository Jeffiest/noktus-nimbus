#pragma once

#include <initializer_list>
#include <string_view>
#include <variant>

#include "title/title_rect.hpp"

/**
 * The title's, the opening's and the attract's pictures from their scene documents (docs/UI_FRAMEWORK.md, "The game's screens"), given in the
 * title units' own rectangles (CRect<int>); kept apart from game/menu_tree.hpp so a unit that includes the PS2 libraries' headers needn't include the
 * canvas's.
 */
namespace dc::game {

class CTexture;

/** How opaque: the GS's alpha, taken as an unsigned char as retail's calls took it. */
struct TitleAlpha {
    int alpha = 0;
};

/** Where something stands, for a bound `position`. */
struct TitlePlace {
    int x = 0;
    int y = 0;
};

/** A value of a scene's by its name: whether something shows, how many there are, how opaque, a place, a rectangle (for a bound `rect` or `region`), or
 * a picture. */
struct TitleValue {
    std::string_view                                                     name;
    std::variant<bool, int, TitleAlpha, TitlePlace, CRect<int>, CTexture *> value;
};

/** A scene of the game's drawn now with these values, the rest as they were last given, sampled as retail's bilinear switch is set. */
void DrawTitleScene(std::string_view id, std::initializer_list<TitleValue> values);

/** Values given a scene before it's drawn, for one with more than fit a call. */
void SetTitleValues(std::string_view id, std::initializer_list<TitleValue> values);

} // namespace dc::game
