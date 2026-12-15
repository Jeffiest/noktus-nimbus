#pragma once

#include <vector>

#include "rect.hpp"
#include "render/types.hpp"
#include "text/glyphs.hpp"

namespace dc::text {

/**
 * Draws a pad button's symbol (text/glyphs.hpp) centred in a slot of 2D screen space, keeping
 * the art's proportions; grow adds pixels on every side. False when the game's own art is used.
 */
bool GlyphDrawSlot(glyphs::Button button, const game::CRect_i_ &slot, int alpha, float grow = 0.0f);

/**
 * GlyphDrawSlot's quads, made but not drawn: added to `quads` as it would draw them (y in the current target's rows), with the picture they
 * are from. False, adding nothing, when the game's own art is used.
 */
bool GlyphSlotQuads(glyphs::Button button, const game::CRect_i_ &slot, int alpha, float grow, std::vector<render::Vertex2D> &quads,
                    render::TextureBinding &binding);

/**
 * Counts the button symbols painted into the named texture
 * that GlyphReplaceSprite and GlyphOverlaySprite know about.
 */
int GlyphBakedCount(const char *texture);

/**
 * Draws a button symbol in place of a sprite whose texel rectangle is about one of the painted
 * boxes in its texture; true when drawn, so the caller skips the sprite.
 */
bool GlyphReplaceSprite(const char *texture, const game::CRect_i_ &screen, const game::CRect_i_ &texel, int alpha);

/**
 * Draws button symbols over painted boxes lying within a larger sprite;
 * call after drawing the sprite.
 */
void GlyphOverlaySprite(const char *texture, const game::CRect_i_ &screen, const game::CRect_i_ &texel, int alpha);

} // namespace dc::text
