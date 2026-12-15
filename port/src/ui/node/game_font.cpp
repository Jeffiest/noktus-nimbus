#include "ui/node/game_font.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

#include "ui/framework/internal.hpp"
#include "ui/framework/text.hpp"

namespace dc::ui::node {

namespace {

// The game's line spacing at its own size (TextStyle::line_height).
constexpr float kLineHeight = 24.0f;

u8 Byte(float value) { return static_cast<u8>(std::clamp(std::lround(value * 255.0f), 0L, 255L)); }

constexpr std::array<u32, 6> kPalette = {ColorWhite, ColorGold, ColorYellow, ColorBlue, ColorGreen, ColorGrey};

class GameLine final : public TextLine {
public:
    GameLine(std::string_view text, float size, FontWeight weight, const Lettering &lettering, bool keep_game_random)
        : m_lettering(lettering), m_size(size), m_weight(weight) {
        m_label.KeepGameRandom(keep_game_random);
        m_label.SetStyle(Style(Color{}, Alignment::Left));
        m_label.SetText(text);
    }

    float Width() const override { return static_cast<float>(m_label.GetWidth()); }

    void Draw(Canvas &canvas, Vec2 at, HAlign align, const Color &modulate) const override {
        const float alpha = m_lettering.color.a * modulate.a;
        if (alpha <= 0.0f) {
            return;
        }
        m_label.SetStyle(Style(modulate, align == HAlign::Left     ? Alignment::Left
                                         : align == HAlign::Center ? Alignment::Center
                                                                   : Alignment::Right));
        detail::TextOn(canvas, [&] { m_label.DrawAt(at.x, at.y, static_cast<int>(std::clamp(std::lround(alpha * 128.0f), 0L, 128L))); });
    }

private:
    // The lettering under a modulate as the label's style: a fill exactly one of the palette's draws in that palette colour.
    TextStyle Style(const Color &modulate, Alignment align) const {
        TextStyle style;
        style.align = align;
        style.drop_shadow = m_lettering.shadow;
        style.scale = m_size;
        style.xscale = m_lettering.xscale;
        style.yscale = m_lettering.yscale;
        style.weight = m_weight;
        style.outline_width = m_lettering.outline;
        style.raised_bevel = m_lettering.bevel;
        style.recessed = m_lettering.recessed;
        style.painted = m_lettering.painted;
        style.letter = m_lettering.letter;
        style.see_through = m_lettering.see_through;
        style.halo = m_lettering.halo;
        style.halo_strength = m_lettering.halo_strength;
        style.kern = m_lettering.kern;
        style.ink_spacing = m_lettering.ink_spacing;

        const auto tint = [&](const Color &color, u8 &r, u8 &g, u8 &b) {
            const Color tinted = color * modulate;
            r = Byte(tinted.r);
            g = Byte(tinted.g);
            b = Byte(tinted.b);
        };
        tint(m_lettering.color, style.fill_r, style.fill_g, style.fill_b);
        style.use_custom_rgb = true;
        for (const u32 palette : kPalette) {
            unsigned char rgb[3];
            detail::ColorToRgb(palette, rgb);
            if (rgb[0] == style.fill_r && rgb[1] == style.fill_g && rgb[2] == style.fill_b) {
                style.use_custom_rgb = false;
                style.color = palette;
                break;
            }
        }
        tint(m_lettering.outline_color, style.outline_r, style.outline_g, style.outline_b);
        tint(m_lettering.bevel_color, style.bevel_r, style.bevel_g, style.bevel_b);
        tint(m_lettering.recess_dark, style.recess_dark_r, style.recess_dark_g, style.recess_dark_b);
        tint(m_lettering.recess_light, style.recess_light_r, style.recess_light_g, style.recess_light_b);
        return style;
    }

    Lettering     m_lettering;
    float         m_size;
    FontWeight    m_weight;
    mutable ui::Label m_label;
};

} // namespace

std::unique_ptr<TextLine> GameFont::Shape(std::string_view text, float size, const Lettering &lettering) const {
    return std::make_unique<GameLine>(text, size, m_weight, lettering, m_keep_game_random);
}

namespace {

// A line laid out once, drawn by every label it's shaped for.
class SharedLine final : public TextLine {
public:
    explicit SharedLine(std::shared_ptr<const TextLine> line) : m_line(std::move(line)) {}
    float Width() const override { return m_line->Width(); }
    void  Draw(Canvas &canvas, Vec2 at, HAlign align, const Color &modulate) const override { m_line->Draw(canvas, at, align, modulate); }

private:
    std::shared_ptr<const TextLine> m_line;
};

} // namespace

std::unique_ptr<TextLine> LaidOnceFont::Shape(std::string_view text, float size, const Lettering &lettering) const {
    auto found = std::ranges::find_if(m_laid, [&](const Laid &laid) { return laid.text == text && laid.size == size && laid.lettering == lettering; });
    if (found == m_laid.end()) {
        m_laid.push_back({.text = std::string(text), .size = size, .lettering = lettering, .line = m_font->Shape(text, size, lettering)});
        found = m_laid.end() - 1;
    }
    return std::make_unique<SharedLine>(found->line);
}

float GameFont::LineHeight(float size) const { return kLineHeight * size; }

Color GameTextColor(u32 palette) {
    unsigned char rgb[3];
    detail::ColorToRgb(palette, rgb);
    return Color::Bytes(rgb[0], rgb[1], rgb[2]);
}

} // namespace dc::ui::node
