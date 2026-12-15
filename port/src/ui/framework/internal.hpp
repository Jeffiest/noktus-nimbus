#pragma once

// battlemenu.hpp and memcard.hpp for the game's own menu drawing: its colour gradients and the
// menus' frame (DrawMenuWaku).
#include "battlemenu.hpp"
#include "memcard.hpp"
#include "memorycardaccess.hpp"
#include "menu_draw.hpp"
#include "menu_tree.hpp"
#include "menuetc.hpp"
#include "mglib.hpp"
#include "platform/config.hpp"
#include "render/draw2d.hpp"
#include "snd.hpp"
#include "texture.hpp"
#include "text/caption_text.hpp"
#include "ui/framework.hpp"
#include "ui/node/render_canvas.hpp"
#include "ui/node/root.hpp"

namespace dc::ui::detail {

/**
 * Default capital letter height in logical pixels at unit scale.
 */
inline constexpr float kBaseCapHeight = 14.5f;

/**
 * Texture block index used by system message windows.
 */
inline constexpr int kMessageTextureBlock = 0x1A;

/**
 * Temporary override that disables global text drop shadows while in scope.
 */
struct ScopedShadow {
    int  saved_shadow = 0; /**< Previous text shadow configuration value. */
    bool active = false;   /**< Whether the shadow configuration was modified. */

    /**
     * Suppresses global text drop shadows when enable_shadow is false.
     */
    explicit ScopedShadow(bool enable_shadow) {
        if (!enable_shadow) {
            platform::Config &cfg = const_cast<platform::Config &>(platform::ConfigGet());
            saved_shadow = cfg.text_shadow;
            cfg.text_shadow = 0;
            active = true;
        }
    }

    /**
     * Restores the previous text shadow setting upon destruction.
     */
    ~ScopedShadow() {
        if (active) {
            platform::Config &cfg = const_cast<platform::Config &>(platform::ConfigGet());
            cfg.text_shadow = saved_shadow;
        }
    }
};

/**
 * Finds a loaded menu texture by name and ensures its texture block is resident.
 */
inline game::CTexture *FindMenuTexture(const char *name, game::CTexture *cached = nullptr) {
    if (cached != nullptr) {
        if (cached->block >= 0) {
            game::MenuTextureReload(cached->block);
        }
        return cached;
    }
    game::CTexture *tex = render::draw2d::Get().find_texture(name);
    if (tex == nullptr) {
        tex = game::TexManager.GetTexture(const_cast<char *>(name), -1);
    }
    if (tex != nullptr && tex->block >= 0) {
        game::MenuTextureReload(tex->block);
    }
    return tex;
}

/**
 * Returns the gaiji font texture containing a solid white texel for untextured fills.
 */
inline game::CTexture *GetWhitePixelTex() {
    return FindMenuTexture("gaiji");
}

/**
 * Returns the personal board texture and ensures its block is resident.
 */
inline game::CTexture *GetPerBoardTex() {
    return FindMenuTexture("perbrd", game::PerBoardTex);
}

/**
 * Returns the weapon status texture and ensures its block is resident.
 */
game::CTexture *LoadedStoneBannerTex();

inline game::CTexture *GetWepStatusTex() {
    if (game::CTexture *loaded = LoadedStoneBannerTex()) {
        return FindMenuTexture("wepstatus", loaded);
    }
    return FindMenuTexture("wepstatus", game::WepStatus);
}

/** How a sprite drawn now would sample, as the game's bilinear switch is set: a canvas filter for drawing where retail's looks drew. */
inline node::TextureFilter SwitchFilter() { return game::PortBilinear() != 0 ? node::TextureFilter::Linear : node::TextureFilter::Nearest; }

/** A canvas's filter set for as long as it's in scope (a look that samples its pictures nearest whatever it's drawn in, as it did). */
class ScopedCanvasFilter {
public:
    ScopedCanvasFilter(node::Canvas &canvas, node::TextureFilter filter) : m_canvas(canvas), m_saved(canvas.filter) { canvas.filter = filter; }
    ScopedCanvasFilter(const ScopedCanvasFilter &) = delete;
    ScopedCanvasFilter &operator=(const ScopedCanvasFilter &) = delete;
    ~ScopedCanvasFilter() { m_canvas.filter = m_saved; }

private:
    node::Canvas       &m_canvas;
    node::TextureFilter m_saved;
};

/** A retail rectangle as the canvas's. */
inline node::Rect2 CanvasRect(const game::CRect_i_ &rect) {
    return {static_cast<float>(rect.x), static_cast<float>(rect.y), static_cast<float>(rect.width), static_cast<float>(rect.height)};
}

/** One of the menus' sprites as painted, at an alpha (DrawMenu2DSprite's alpha form), on a canvas. */
inline void Sprite(node::Canvas &canvas, const game::CTexture *texture, const game::CRect_i_ &dest, const game::CRect_i_ &source, unsigned char alpha) {
    canvas.DrawTexture(node::GamePicture(texture), CanvasRect(dest), CanvasRect(source), {1.0f, 1.0f, 1.0f, static_cast<float>(alpha) / 128.0f});
}

/** One of the menus' sprites at a colour and alpha of the GS's (DrawMenu2DSprite's coloured form, even at 0x80), on a canvas. */
inline void SpriteColoured(node::Canvas &canvas, const game::CTexture *texture, const game::CRect_i_ &dest, const game::CRect_i_ &source,
                           unsigned char r, unsigned char g, unsigned char b, unsigned char alpha) {
    canvas.DrawTextureAs(node::GamePicture(texture), CanvasRect(dest), CanvasRect(source),
                         {static_cast<float>(r) / 128.0f, static_cast<float>(g) / 128.0f, static_cast<float>(b) / 128.0f,
                          static_cast<float>(alpha) / 128.0f},
                         node::SpriteCall::MenuColoured);
}

/**
 * A filled rectangle with optional 2-pixel stepped corner rounding, on a canvas.
 */
inline void DrawRoundedRect(node::Canvas &canvas, game::CTexture *tex, int x, int y, int w, int h, unsigned char r, unsigned char g, unsigned char b,
                            int alpha, bool rounded) {
    if (tex == nullptr || w <= 0 || h <= 0 || alpha <= 0) {
        return;
    }
    const game::CRect_i_ uv_white(0x6A, 0x6E, 1, 1);
    const auto           a = static_cast<unsigned char>(alpha);

    if (!rounded || w < 6 || h < 6) {
        SpriteColoured(canvas, tex, game::CRect_i_(x, y, w, h), uv_white, r, g, b, a);
        return;
    }

    SpriteColoured(canvas, tex, game::CRect_i_(x + 2, y, w - 4, 1), uv_white, r, g, b, a);
    SpriteColoured(canvas, tex, game::CRect_i_(x + 1, y + 1, w - 2, 1), uv_white, r, g, b, a);
    SpriteColoured(canvas, tex, game::CRect_i_(x, y + 2, w, h - 4), uv_white, r, g, b, a);
    SpriteColoured(canvas, tex, game::CRect_i_(x + 1, y + h - 2, w - 2, 1), uv_white, r, g, b, a);
    SpriteColoured(canvas, tex, game::CRect_i_(x + 2, y + h - 1, w - 4, 1), uv_white, r, g, b, a);
}

/** Controls a builder adds (retail's pieces, game/menu_tree.hpp) drawn on a canvas, sampled as the canvas is. */
template <typename Build>
void DrawTreeOn(node::Canvas &canvas, Build &&build) {
    node::Root root;
    build(root.Content());
    root.Content().texture_filter = canvas.filter;
    root.Layout();
    root.Draw(canvas);
}

/** Quads made for the 2D layer's own drawing (the captions', y in the target's rows) drawn on a canvas, sampled as their picture says. */
inline void DrawLaidQuads(node::Canvas &canvas, const render::TextureBinding &binding, std::span<const render::Vertex2D> quads) {
    const std::vector<node::QuadVertex> corners = node::LaidQuadVertices(quads);
    const ScopedCanvasFilter            filter(canvas, binding.filter == render::Filter::Linear ? node::TextureFilter::Linear
                                                                                                : node::TextureFilter::Nearest);
    canvas.DrawQuads(node::OwnPicture(binding, {}), corners);
}

/**
 * The game's text drawn on a canvas: the captions' quads (the framework's scaled text, the painted words and titles) and the message
 * windows' trees (the game's own text) go to it, in the order they're drawn.
 */
template <typename Draw>
void TextOn(node::Canvas &canvas, Draw &&draw) {
    const text::caption::ScopedQuadSink sink(
        [&canvas](std::span<const render::Vertex2D> quads, const render::TextureBinding &binding) { DrawLaidQuads(canvas, binding, quads); });
    const game::ScopedTreeCanvas trees(canvas);
    draw();
}

/** Draws on a canvas of its own where a look is drawn outside a tree, sampling as the game's switch is set. */
template <typename Draw>
void OnOwnCanvas(Draw &&draw) {
    node::RenderCanvas canvas;
    canvas.filter = SwitchFilter();
    draw(canvas);
}

/**
 * Converts a UI color constant into 8-bit RGB channels.
 */
inline void ColorToRgb(u32 color, unsigned char (&out)[3]) {
    switch (color) {
        case ColorGold:
            out[0] = 235;
            out[1] = 192;
            out[2] = 75;
            break;
        case ColorYellow:
            out[0] = 240;
            out[1] = 232;
            out[2] = 120;
            break;
        case ColorBlue:
            out[0] = 110;
            out[1] = 175;
            out[2] = 255;
            break;
        // The game's green and grey, brought up as its yellow and white are.
        case ColorGreen:
            out[0] = 120;
            out[1] = 232;
            out[2] = 120;
            break;
        case ColorGrey:
            out[0] = 180;
            out[1] = 178;
            out[2] = 174;
            break;
        case ColorWhite:
        default:
            out[0] = 240;
            out[1] = 238;
            out[2] = 232;
            break;
    }
}

} // namespace dc::ui::detail
