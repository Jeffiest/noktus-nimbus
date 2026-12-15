#include "title/title_tree.hpp"

#include "menu_tree.hpp"

namespace dc::game {

namespace {

CRect_i_ Rect(const CRect<int> &rect) { return CRect_i_(rect.x, rect.y, rect.w, rect.h); }

} // namespace

void DrawTitleTree(const std::function<void(ui::node::Control &)> &build) {
    DrawMenuTree([&](ui::node::Control &parent) { build(parent); });
}

ui::node::TextureRect &AddTitleSprite(ui::node::Control &parent, CTexture *texture, const CRect<int> &screen, const CRect<int> &texel,
                                      unsigned char alpha) {
    return AddMenuSpritePlain(parent, texture, Rect(screen), Rect(texel), alpha);
}

ui::node::TextureRect &AddTitleSprite(ui::node::Control &parent, CTexture *texture, const CRect_i_ &screen, const CRect_i_ &texel, unsigned char alpha) {
    return AddMenuSpritePlain(parent, texture, screen, texel, alpha);
}

ui::node::TextureRect &AddTitleSprite(ui::node::Control &parent, CTexture *texture, const CRect<int> &screen, const CRect<int> &texel,
                                      unsigned char red, unsigned char green, unsigned char blue, unsigned char alpha) {
    ui::node::TextureRect &sprite = AddMenuSpritePlain(parent, texture, Rect(screen), Rect(texel), alpha);
    sprite.modulate = {static_cast<float>(red) / 128.0f, static_cast<float>(green) / 128.0f, static_cast<float>(blue) / 128.0f, MenuAlpha(alpha)};
    return sprite;
}

void AddTitleBox(ui::node::Control &parent, const CRect<int> &rect, unsigned char red, unsigned char green, unsigned char blue, unsigned char alpha) {
    AddMenuBox(parent, Rect(rect), red, green, blue, alpha);
}

} // namespace dc::game
