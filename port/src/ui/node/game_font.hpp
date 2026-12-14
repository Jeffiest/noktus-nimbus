#pragma once

#include <memory>
#include <string>
#include <vector>

#include "ui/framework/types.hpp"
#include "ui/node/canvas.hpp"

/**
 * The game's fonts for the control tree, drawn as the framework's labels draw them (docs/UI_FRAMEWORK.md, "Text"): the game's own text
 * renderer for a line at its own size, weight and colour with no outline, and the scaled renderer (Chronicle Sharp, or the title and
 * status faces) for every other.
 */
namespace dc::ui::node {

/** One face of the game's fonts. */
class GameFont final : public Font {
public:
    /**
     * `keep_game_random`: lay lines out without drawing on the game's random numbers (text::GameText::KeepGameRandom), for text where
     * retail lays none out.
     */
    explicit GameFont(FontWeight weight = FontWeight::Normal, bool keep_game_random = false)
        : m_weight(weight), m_keep_game_random(keep_game_random) {}

    std::unique_ptr<TextLine> Shape(std::string_view text, float size, const Lettering &lettering) const override;
    float                     LineHeight(float size) const override;
    bool                      BreaksLines() const override { return true; }

private:
    FontWeight m_weight;
    bool       m_keep_game_random;
};

/**
 * A font that lays each text out once and draws that line again each time it's asked for (as a screen's static text::GameText did, laid out
 * again only when its text changed): for a tree built anew each draw over text retail laid out once, so the game's random numbers are drawn
 * on as retail drew on them, at the first layout only. Lines are kept for the run.
 */
class LaidOnceFont final : public Font {
public:
    explicit LaidOnceFont(std::shared_ptr<const Font> font) : m_font(std::move(font)) {}

    std::unique_ptr<TextLine> Shape(std::string_view text, float size, const Lettering &lettering) const override;
    float                     LineHeight(float size) const override { return m_font->LineHeight(size); }
    bool                      BreaksLines() const override { return m_font->BreaksLines(); }

private:
    struct Laid {
        std::string                     text;
        float                           size;
        Lettering                       lettering;
        std::shared_ptr<const TextLine> line;
    };

    std::shared_ptr<const Font> m_font;
    mutable std::vector<Laid>   m_laid;
};

/**
 * The colour a line of the game's text in this palette colour (ColorWhite, ColorGold...) is drawn in, as a lettering colour: a lettering
 * in exactly one of these draws in the palette colour, so on the game's renderer where the line can be.
 */
Color GameTextColor(u32 palette);

} // namespace dc::ui::node
