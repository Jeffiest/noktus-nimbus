#pragma once

#include <functional>

#include "title/title_rect.hpp"

namespace dc::ui::node {
class Control;
class TextureRect;
} // namespace dc::ui::node

/**
 * The title's, the opening's and the attract's pictures as control trees (docs/UI_FRAMEWORK.md, "Screens on it"), built in the title
 * units' own rectangles (CRect<int>); kept apart from game/menu_tree.hpp so a unit that includes the PS2 libraries' headers needn't
 * include the canvas's.
 */
namespace dc::game {

class CTexture;
class CRect_i_;

/** Builds a tree and draws it now, sampled as retail's bilinear switch is set (DrawMenuTree). */
void DrawTitleTree(const std::function<void(ui::node::Control &)> &build);

/** One of retail's sprites through its plain call at an alpha (set2DSprite's alpha form). */
ui::node::TextureRect &AddTitleSprite(ui::node::Control &parent, CTexture *texture, const CRect<int> &screen, const CRect<int> &texel,
                                      unsigned char alpha);

/** As AddTitleSprite, in the rest of the game's rectangles (the title loop's, the boot warning's). */
ui::node::TextureRect &AddTitleSprite(ui::node::Control &parent, CTexture *texture, const CRect_i_ &screen, const CRect_i_ &texel, unsigned char alpha);

/** One of retail's sprites through its plain call at a colour and alpha of the GS's (set2DSprite's coloured form). */
ui::node::TextureRect &AddTitleSprite(ui::node::Control &parent, CTexture *texture, const CRect<int> &screen, const CRect<int> &texel,
                                      unsigned char red, unsigned char green, unsigned char blue, unsigned char alpha);

/** A box filled as MGFillBox fills it, its rectangle as MGFillBox takes it (AddMenuBox). */
void AddTitleBox(ui::node::Control &parent, const CRect<int> &rect, unsigned char red, unsigned char green, unsigned char blue, unsigned char alpha);

} // namespace dc::game
