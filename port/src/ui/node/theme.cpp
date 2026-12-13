#include "ui/node/theme.hpp"

#include <format>

namespace dc::ui::node {

namespace {

std::string Key(std::string_view type, std::string_view name) {
    return std::format("{}/{}", type, name);
}

// A look from a theme or the first theme under it that has one.
template <typename T, typename Get>
T Lookup(const Theme *theme, Get get) {
    for (; theme != nullptr; theme = theme->fallback.get()) {
        if (T found = get(*theme)) {
            return found;
        }
    }
    return T{};
}

std::shared_ptr<const Theme> &DefaultThemeSlot() {
    static std::shared_ptr<const Theme> theme = std::make_shared<Theme>();
    return theme;
}

} // namespace

void StyleBoxFlat::Draw(Canvas &canvas, const Rect2 &rect, const Color &modulate) const {
    const Color fill = background * modulate;
    const Color edge = border_color * modulate;
    if (fill.a > 0.0f) {
        canvas.DrawRect({rect.x + border.left, rect.y + border.top, rect.w - border.left - border.right, rect.h - border.top - border.bottom}, fill);
    }
    if (edge.a <= 0.0f) {
        return;
    }
    if (border.top > 0.0f) {
        canvas.DrawRect({rect.x, rect.y, rect.w, border.top}, edge);
    }
    if (border.bottom > 0.0f) {
        canvas.DrawRect({rect.x, rect.Bottom() - border.bottom, rect.w, border.bottom}, edge);
    }
    if (border.left > 0.0f) {
        canvas.DrawRect({rect.x, rect.y + border.top, border.left, rect.h - border.top - border.bottom}, edge);
    }
    if (border.right > 0.0f) {
        canvas.DrawRect({rect.Right() - border.right, rect.y + border.top, border.right, rect.h - border.top - border.bottom}, edge);
    }
}

void StyleBoxTexture::Draw(Canvas &canvas, const Rect2 &rect, const Color &modulate) const {
    if (!texture) {
        return;
    }
    const Rect2 source = region.w > 0.0f && region.h > 0.0f ? region : Rect2{0.0f, 0.0f, texture.size.x, texture.size.y};
    const Color color = tint * modulate;
    if (patch == Margins{}) {
        canvas.DrawTexture(texture, rect, source, color);
        return;
    }
    // Three columns and three rows, in the picture and on the screen: the corners as painted, the edges and middle stretched.
    const float src_x[4] = {source.x, source.x + patch.left, source.Right() - patch.right, source.Right()};
    const float src_y[4] = {source.y, source.y + patch.top, source.Bottom() - patch.bottom, source.Bottom()};
    const float dst_x[4] = {rect.x, rect.x + patch.left, rect.Right() - patch.right, rect.Right()};
    const float dst_y[4] = {rect.y, rect.y + patch.top, rect.Bottom() - patch.bottom, rect.Bottom()};
    for (int row = 0; row < 3; row++) {
        for (int column = 0; column < 3; column++) {
            if (row == 1 && column == 1 && !draw_center) {
                continue;
            }
            const Rect2 dst{dst_x[column], dst_y[row], dst_x[column + 1] - dst_x[column], dst_y[row + 1] - dst_y[row]};
            const Rect2 src{src_x[column], src_y[row], src_x[column + 1] - src_x[column], src_y[row + 1] - src_y[row]};
            if (dst.w > 0.0f && dst.h > 0.0f && src.w > 0.0f && src.h > 0.0f) {
                canvas.DrawTexture(texture, dst, src, color);
            }
        }
    }
}

void Theme::SetColor(std::string_view type, std::string_view name, const Color &color) {
    m_colors[Key(type, name)] = color;
}

void Theme::SetConstant(std::string_view type, std::string_view name, float value) {
    m_constants[Key(type, name)] = value;
}

void Theme::SetFont(std::string_view type, std::string_view name, std::shared_ptr<const Font> font) {
    m_fonts[Key(type, name)] = std::move(font);
}

void Theme::SetFontSize(std::string_view type, std::string_view name, float size) {
    m_font_sizes[Key(type, name)] = size;
}

void Theme::SetStyleBox(std::string_view type, std::string_view name, std::shared_ptr<const StyleBox> box) {
    m_boxes[Key(type, name)] = std::move(box);
}

void Theme::SetSound(std::string_view type, std::string_view name, std::string_view sound) {
    m_sounds[Key(type, name)] = std::string(sound);
}

std::optional<Color> Theme::GetColor(std::string_view type, std::string_view name) const {
    const std::string key = Key(type, name);
    return Lookup<std::optional<Color>>(this, [&](const Theme &theme) -> std::optional<Color> {
        const auto found = theme.m_colors.find(key);
        return found != theme.m_colors.end() ? std::optional(found->second) : std::nullopt;
    });
}

std::optional<float> Theme::GetConstant(std::string_view type, std::string_view name) const {
    const std::string key = Key(type, name);
    return Lookup<std::optional<float>>(this, [&](const Theme &theme) -> std::optional<float> {
        const auto found = theme.m_constants.find(key);
        return found != theme.m_constants.end() ? std::optional(found->second) : std::nullopt;
    });
}

std::shared_ptr<const Font> Theme::GetFont(std::string_view type, std::string_view name) const {
    const std::string key = Key(type, name);
    return Lookup<std::shared_ptr<const Font>>(this, [&](const Theme &theme) -> std::shared_ptr<const Font> {
        const auto found = theme.m_fonts.find(key);
        return found != theme.m_fonts.end() ? found->second : nullptr;
    });
}

std::optional<float> Theme::GetFontSize(std::string_view type, std::string_view name) const {
    const std::string key = Key(type, name);
    return Lookup<std::optional<float>>(this, [&](const Theme &theme) -> std::optional<float> {
        const auto found = theme.m_font_sizes.find(key);
        return found != theme.m_font_sizes.end() ? std::optional(found->second) : std::nullopt;
    });
}

std::shared_ptr<const StyleBox> Theme::GetStyleBox(std::string_view type, std::string_view name) const {
    const std::string key = Key(type, name);
    return Lookup<std::shared_ptr<const StyleBox>>(this, [&](const Theme &theme) -> std::shared_ptr<const StyleBox> {
        const auto found = theme.m_boxes.find(key);
        return found != theme.m_boxes.end() ? found->second : nullptr;
    });
}

std::optional<std::string> Theme::GetSound(std::string_view type, std::string_view name) const {
    const std::string key = Key(type, name);
    return Lookup<std::optional<std::string>>(this, [&](const Theme &theme) -> std::optional<std::string> {
        const auto found = theme.m_sounds.find(key);
        return found != theme.m_sounds.end() ? std::optional(found->second) : std::nullopt;
    });
}

const std::shared_ptr<const Theme> &DefaultTheme() {
    return DefaultThemeSlot();
}

void SetDefaultTheme(std::shared_ptr<const Theme> theme) {
    DefaultThemeSlot() = theme ? std::move(theme) : std::make_shared<Theme>();
}

} // namespace dc::ui::node
