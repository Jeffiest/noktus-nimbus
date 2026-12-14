#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gfx/gfx.hpp"
#include "ui/node/canvas.hpp"

/**
 * The control tree drawn by the game's renderer (docs/UI_FRAMEWORK.md, "Drawing"), and the one place the tree meets retail's drawing. A
 * picture of retail's menus is drawn as the old menus drew it, through DrawMenu2DSprite, so the port's swaps for its sprites (a
 * controller's button glyphs, translated painted titles) still take it; the port's own pictures and fills go straight to draw2d. Retail's
 * texture blocks and bilinear switch are dealt with here, never by a screen.
 */
namespace dc::ui::node {

/**
 * A picture of retail's menus by its name in the texture manager ("gaiji", "perbrd"), found and its block made resident each time it's
 * drawn. Its size is the picture's if it's loaded when asked for, else empty: ask once it's loaded where the size matters.
 */
TextureRef MenuPicture(std::string_view name);

/**
 * A pack's picture by its path in the packs (PNG or KTX2, the highest-priority pack's file, as every pack file is), read at once so its
 * size is known and made a texture the first time it's drawn (none can be before the renderer is up); kept for the run, as packs change
 * only at a start. Its size is its pixels'. Empty, saying why, where it can't be read.
 */
TextureRef PackPicture(std::string_view path, std::string &why);

/** A picture of the port's own (render::CreateTexture), of this size in texels; drawn with the canvas's filter, not the binding's. */
TextureRef OwnPicture(const gfx::TextureBinding &binding, Vec2 size);

/** A picture of the port's own about to be destroyed: every TextureRef to it draws nothing from now on, even if its handle is reused. */
void ForgetOwnPicture(const gfx::TextureBinding &binding);

/**
 * A canvas on the game's 2D drawing, in the logical 640x480 frame. Its clips hold for the 2D drawn through draw2d::State or SpriteState
 * while they're pushed (sprites, the game's text and captions), within any clip already set when it was made, which it puts back.
 */
class RenderCanvas final : public Canvas {
public:
    RenderCanvas();
    RenderCanvas(const RenderCanvas &) = delete;
    RenderCanvas &operator=(const RenderCanvas &) = delete;
    ~RenderCanvas() override;

    void DrawRect(const Rect2 &rect, const Color &color) override;
    void DrawTexture(const TextureRef &texture, const Rect2 &dest, const Rect2 &source, const Color &color) override;
    void DrawTextureShaded(const TextureRef &texture, const Rect2 &dest, const Rect2 &source, const Color &top, const Color &bottom) override;
    void PushClip(const Rect2 &rect) override;
    void PopClip() override;

private:
    void ApplyClip() const;

    std::optional<Rect2> m_outer;  /**< The clip set when it was made. */
    std::vector<Rect2>   m_clips;  /**< Each clip as pushed, already within the one before it. */
};

} // namespace dc::ui::node
