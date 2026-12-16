#include "ui/node/widgets.hpp"

#include <algorithm>
#include <cmath>

#include "ui/node/root.hpp"

namespace dc::ui::node {

namespace {

Rect2 Inset(const Rect2 &rect, const Margins &margins) {
    return {rect.x + margins.left, rect.y + margins.top, std::max(0.0f, rect.w - margins.left - margins.right),
            std::max(0.0f, rect.h - margins.top - margins.bottom)};
}

Margins ContentMargins(const std::shared_ptr<const StyleBox> &box) { return box != nullptr ? box->content_margins : Margins{}; }

// Lines of a paragraph wrapped at spaces to `wrap`, measured by shaping each candidate line; a word wider than the width stands alone.
std::vector<std::string> Wrap(std::string_view paragraph, const Font &font, float size, const Lettering &lettering, float wrap) {
    std::vector<std::string> lines;
    std::string              line;
    std::size_t              start = 0;
    while (start <= paragraph.size()) {
        std::size_t end = paragraph.find(' ', start);
        if (end == std::string_view::npos) {
            end = paragraph.size();
        }
        const std::string_view word = paragraph.substr(start, end - start);
        std::string            joined = line.empty() ? std::string(word) : line + " " + std::string(word);
        if (!line.empty() && font.Shape(joined, size, lettering)->Width() > wrap) {
            lines.push_back(std::move(line));
            line = std::string(word);
        } else {
            line = std::move(joined);
        }
        start = end + 1;
    }
    lines.push_back(std::move(line));
    return lines;
}

} // namespace

// ---- TextBlock ----

void TextBlock::Set(std::string_view text, std::shared_ptr<const Font> font, float size, const Lettering &lettering, float wrap) {
    wrap = std::max(0.0f, wrap);
    if (m_shaped && m_text == text && m_font == font && m_size == size && m_lettering == lettering && m_wrap == wrap) {
        return;
    }
    m_text = std::string(text);
    m_font = std::move(font);
    m_size = size;
    m_lettering = lettering;
    m_wrap = wrap;
    m_shaped = true;
    m_lines.clear();
    m_breaks = 0;
    if (m_font == nullptr || m_text.empty()) {
        return;
    }
    if (wrap <= 0.0f && m_font->BreaksLines()) {
        m_breaks = static_cast<std::size_t>(std::ranges::count(m_text, '\n'));
        m_lines.push_back(m_font->Shape(m_text, size, lettering));
        return;
    }
    std::size_t start = 0;
    while (start <= m_text.size()) {
        std::size_t end = m_text.find('\n', start);
        if (end == std::string::npos) {
            end = m_text.size();
        }
        const std::string_view paragraph = std::string_view(m_text).substr(start, end - start);
        if (wrap > 0.0f) {
            for (const std::string &line : Wrap(paragraph, *m_font, size, lettering, wrap)) {
                m_lines.push_back(m_font->Shape(line, size, lettering));
            }
        } else {
            m_lines.push_back(m_font->Shape(paragraph, size, lettering));
        }
        start = end + 1;
    }
}

Vec2 TextBlock::Size(float line_spacing) const {
    if (m_lines.empty()) {
        return {};
    }
    float width = 0.0f;
    for (const std::unique_ptr<TextLine> &line : m_lines) {
        width = std::max(width, line->Width());
    }
    const auto count = static_cast<float>(m_lines.size() + m_breaks);
    return {width, m_font->LineHeight(m_size) * count + line_spacing * (count - 1.0f)};
}

void TextBlock::Draw(Canvas &canvas, const Rect2 &rect, HAlign align, VAlign valign, const Color &modulate, float line_spacing) const {
    if (m_lines.empty()) {
        return;
    }
    const float height = Size(line_spacing).y;
    float       y = rect.y;
    if (valign == VAlign::Center) {
        y = rect.y + (rect.h - height) * 0.5f;
    } else if (valign == VAlign::Bottom) {
        y = rect.Bottom() - height;
    }
    const float x = align == HAlign::Left ? rect.x : align == HAlign::Center ? rect.x + rect.w * 0.5f : rect.Right();
    const float step = m_font->LineHeight(m_size) + line_spacing;
    for (const std::unique_ptr<TextLine> &line : m_lines) {
        line->Draw(canvas, {x, y}, align, modulate);
        y += step;
    }
}

Lettering ThemeLettering(const Control &control, std::string_view color_name) {
    Lettering lettering;
    lettering.color = control.ThemeColor(color_name, control.ThemeColor("font_color", lettering.color));
    lettering.outline = control.ThemeConstant("outline_size", 0.0f);
    lettering.outline_color = control.ThemeColor("font_outline_color", lettering.outline_color);
    lettering.shadow = control.ThemeConstant("shadow", 1.0f) != 0.0f;
    return lettering;
}

// ---- ColorRect, Panel ----

void ColorRect::Draw(Canvas &canvas, const Color &modulate) const {
    if (shade) {
        canvas.DrawRectShaded(GetRect(), *shade * modulate);
        return;
    }
    if (box) {
        canvas.DrawRectBox(GetRect(), color * modulate);
        return;
    }
    canvas.DrawRect(GetRect(), color * modulate);
}

void Panel::Draw(Canvas &canvas, const Color &modulate) const {
    if (const std::shared_ptr<const StyleBox> box = ThemeStyleBox("panel")) {
        box->Draw(canvas, GetRect(), modulate);
    }
}

// ---- TextureRect, NinePatchRect ----

Rect2 TextureRect::Source() const {
    Rect2 source = region.w > 0.0f && region.h > 0.0f ? region : Rect2{0.0f, 0.0f, texture.size.x, texture.size.y};
    source.x += frame_step.x * static_cast<float>(frame);
    source.y += frame_step.y * static_cast<float>(frame);
    return source;
}

Vec2 TextureRect::MinimumSize() const {
    if (expand || !texture) {
        return {};
    }
    const Rect2 source = Source();
    return {source.w, source.h};
}

namespace {

// A region of a picture again and again over a rectangle, from its top left: those near enough the screen to be seen on a window twice as wide as the widest at the smallest Interface Size. A region smaller than
// the smallest tile (a pack's mistake: there's no end of them in a screen) isn't tiled but stretched over all of it.
std::vector<Canvas::Tile> Tiled(const Rect2 &rect, const Rect2 &source, const Color &color) {
    if (source.w < TextureRect::kSmallestTile || source.h < TextureRect::kSmallestTile) {
        return {{rect, source, color}};
    }
    // Along one side: the first tile that reaches the screen's near edge and how many there are to its far one, with room either side.
    struct Run {
        int first;
        int end;
    };
    const auto run = [](float start, float length, float tile, float screen, float room) {
        const auto count = [tile](float span) { return static_cast<int>(std::ceil(std::clamp(span, 0.0f, 1.0e7f) / tile)); };
        return Run{.first = std::max(count(-room - start) - 1, 0), .end = count(std::min(length, screen + room - start))};
    };
    const Run                 across = run(rect.x, rect.w, source.w, 640.0f, 1600.0f);
    const Run                 down = run(rect.y, rect.h, source.h, 480.0f, 480.0f);
    // So many within that reach is taken for a pack's mistake too, and would cost a frame its time.
    constexpr long long kMostTiles = 60000;
    if (static_cast<long long>(std::max(across.end - across.first, 0)) * std::max(down.end - down.first, 0) > kMostTiles) {
        return {{rect, source, color}};
    }
    std::vector<Canvas::Tile> tiles;
    for (int row = down.first; row < down.end; row++) {
        for (int column = across.first; column < across.end; column++) {
            const Vec2 from{static_cast<float>(column) * source.w, static_cast<float>(row) * source.h};
            const Vec2 size{std::min(source.w, rect.w - from.x), std::min(source.h, rect.h - from.y)};
            tiles.push_back({{rect.x + from.x, rect.y + from.y, size.x, size.y}, {source.x, source.y, size.x, size.y}, color});
        }
    }
    return tiles;
}

} // namespace

void TextureRect::Draw(Canvas &canvas, const Color &modulate) const {
    Rect2 source = Source();
    if (!texture || source.w <= 0.0f || source.h <= 0.0f) {
        return;
    }
    const Rect2 &rect = GetRect();
    Rect2        dest = rect;
    switch (stretch_mode) {
        case StretchMode::Scale:
            break;
        case StretchMode::Keep:
            dest = {rect.x, rect.y, source.w, source.h};
            break;
        case StretchMode::KeepCentered:
            dest = {rect.x + std::floor((rect.w - source.w) * 0.5f), rect.y + std::floor((rect.h - source.h) * 0.5f), source.w, source.h};
            break;
        case StretchMode::KeepAspectCentered: {
            const float scale = std::min(rect.w / source.w, rect.h / source.h);
            const float w = source.w * scale;
            const float h = source.h * scale;
            dest = {rect.x + (rect.w - w) * 0.5f, rect.y + (rect.h - h) * 0.5f, w, h};
            break;
        }
        case StretchMode::Tile:
        {
            std::vector<Canvas::Tile> tiles = Tiled(rect, source, modulate);
            if (rows) {
                // Each cut at the rows, as the one picture is below; those wholly outside aren't drawn.
                std::erase_if(tiles, [&](const Canvas::Tile &tile) { return tile.dest.Bottom() <= rows->x || tile.dest.y >= rows->y; });
                for (Canvas::Tile &tile : tiles) {
                    const float over = std::max(rows->x - tile.dest.y, 0.0f);
                    const float under = std::max(tile.dest.Bottom() - rows->y, 0.0f);
                    const float scale = tile.source.h / tile.dest.h; // One row for one, but for one stretched over all of it.
                    tile.dest = {tile.dest.x, tile.dest.y + over, tile.dest.w, tile.dest.h - over - under};
                    tile.source = {tile.source.x, tile.source.y + over * scale, tile.source.w, tile.source.h - (over + under) * scale};
                }
            }
            canvas.DrawTiles(texture, tiles, sprite_call);
            return;
        }
    }
    if (rows && dest.h > 0.0f) {
        const float scale = source.h / dest.h;
        if (dest.y < rows->x && dest.Bottom() > rows->x) {
            const float cut = rows->x - dest.y;
            dest = {dest.x, rows->x, dest.w, dest.h - cut};
            source = {source.x, flip_v ? source.y : source.y + cut * scale, source.w, source.h - cut * scale};
        }
        if (dest.y < rows->y && dest.Bottom() > rows->y) {
            const float cut = dest.Bottom() - rows->y;
            dest.h -= cut;
            source = {source.x, flip_v ? source.y + cut * scale : source.y, source.w, source.h - cut * scale};
        }
    }
    if (flip_h) {
        source = {source.x + source.w, source.y, -source.w, source.h};
    }
    if (flip_v) {
        source = {source.x, source.y + source.h, source.w, -source.h};
    }
    if (turn) {
        canvas.DrawTextureTurned(texture, dest, source, modulate, *turn);
        return;
    }
    if (shade) {
        canvas.DrawTextureShaded(texture, dest, source, *shade * modulate);
        return;
    }
    if (sprite_call != SpriteCall::Menu) {
        canvas.DrawTextureAs(texture, dest, source, modulate, sprite_call);
        return;
    }
    canvas.DrawTexture(texture, dest, source, modulate);
}

void TileMap::Draw(Canvas &canvas, const Color &modulate) const {
    if (!texture || region.w <= 0.0f || region.h <= 0.0f) {
        return;
    }
    const Rect2              &rect = GetRect();
    const int                 across = std::max(sheet_columns, 1);
    std::vector<Canvas::Tile> pieces;
    pieces.reserve(tiles.size());
    for (const MapTile &tile : tiles) {
        const Rect2 dest{rect.x + static_cast<float>(tile.column) * cell.x, rect.y + static_cast<float>(tile.row) * cell.y, cell.x, cell.y};
        const Rect2 source{region.x + static_cast<float>(tile.frame % across) * region.w, region.y + static_cast<float>(tile.frame / across) * region.h, region.w, region.h};
        pieces.push_back({dest, source, tile.color * modulate});
    }
    canvas.DrawTiles(texture, pieces, sprite_call);
}

void QuadBatch::AddQuad(const Rect2 &dest, const Rect2 &source, const Color &color) {
    vertices.push_back({{dest.x, dest.y}, {source.x, source.y}, color});
    vertices.push_back({{dest.Right(), dest.y}, {source.Right(), source.y}, color});
    vertices.push_back({{dest.Right(), dest.Bottom()}, {source.Right(), source.Bottom()}, color});
    vertices.push_back({{dest.x, dest.Bottom()}, {source.x, source.Bottom()}, color});
}

void QuadBatch::Draw(Canvas &canvas, const Color &modulate) const {
    if (!texture || vertices.empty()) {
        return;
    }
    const Rect2 &rect = GetRect();
    if (rect.x == 0.0f && rect.y == 0.0f && modulate == Color{1.0f, 1.0f, 1.0f, 1.0f}) {
        canvas.DrawQuads(texture, vertices);
        return;
    }
    std::vector<QuadVertex> placed(vertices);
    for (QuadVertex &corner : placed) {
        corner.position = {corner.position.x + rect.x, corner.position.y + rect.y};
        corner.color = corner.color * modulate;
    }
    canvas.DrawQuads(texture, placed);
}

void NinePatchRect::Draw(Canvas &canvas, const Color &modulate) const {
    StyleBoxTexture box;
    box.texture = texture;
    box.region = region;
    box.patch = patch;
    box.draw_center = draw_center;
    box.Draw(canvas, GetRect(), modulate);
}

// ---- Label ----

Lettering Label::CurrentLettering() const { return label_settings.value_or(ThemeLettering(*this)); }

const TextBlock &Label::Shaped(float wrap) const {
    m_block.Set(m_text, ThemeFont("font"), ThemeFontSize("font_size"), CurrentLettering(), autowrap ? wrap : 0.0f);
    return m_block;
}

Vec2 Label::MinimumSize() const {
    if (autowrap) {
        return {0.0f, Shaped(GetRect().w).Size(line_spacing).y};
    }
    return Shaped(0.0f).Size(line_spacing);
}

void Label::Draw(Canvas &canvas, const Color &modulate) const {
    Shaped(GetRect().w).Draw(canvas, GetRect(), horizontal_alignment, vertical_alignment, modulate, line_spacing);
}

// ---- BaseButton, Button ----

void BaseButton::Press() {
    if (disabled) {
        return;
    }
    if (toggle_mode) {
        button_pressed = !button_pressed;
    }
    PlayThemeSound("pressed");
    if (toggle_mode) {
        toggled.Emit(button_pressed);
    }
    // Last, touching nothing after it: a callback may take the button out of the tree (QueueFree).
    pressed.Emit();
}

bool BaseButton::GuiInput(const InputEvent &event) {
    switch (event.kind) {
        case InputEvent::Kind::Action:
            if (event.action == Action::Accept && event.pressed && !event.repeat && !disabled) {
                Press();
                return true;
            }
            return false;
        case InputEvent::Kind::MouseButton:
            if (event.button != 1 || disabled) {
                return false;
            }
            if (event.pressed) {
                m_held = true;
                return true;
            }
            if (m_held) {
                m_held = false;
                if (GetRect().Contains(event.position)) {
                    Press();
                }
                return true;
            }
            return false;
        default:
            return false;
    }
}

BaseButton::State BaseButton::DrawState() const {
    const bool hovered = GetRoot() != nullptr && GetRoot()->Hovered() == this;
    if (disabled) {
        return State::Disabled;
    }
    if ((toggle_mode && button_pressed) || (m_held && hovered)) {
        return State::Pressed;
    }
    return hovered ? State::Hover : State::Normal;
}

Rect2 BaseButton::DrawSurface(Canvas &canvas, const Color &modulate) const {
    static constexpr std::string_view kNames[] = {"disabled", "pressed", "hover", "normal"};
    std::shared_ptr<const StyleBox>   box = ThemeStyleBox(kNames[static_cast<int>(DrawState())]);
    if (box == nullptr) {
        box = ThemeStyleBox("normal");
    }
    if (box != nullptr) {
        box->Draw(canvas, GetRect(), modulate);
    }
    if (HasFocus()) {
        if (const std::shared_ptr<const StyleBox> focus = ThemeStyleBox("focus")) {
            focus->Draw(canvas, GetRect(), modulate);
        }
    }
    return Inset(GetRect(), ContentMargins(box));
}

const TextBlock &Button::Shaped() const {
    std::string_view color = "font_color";
    switch (DrawState()) {
        case State::Disabled:
            color = "font_disabled_color";
            break;
        case State::Pressed:
            color = "font_pressed_color";
            break;
        case State::Hover:
            color = "font_hover_color";
            break;
        case State::Normal:
            color = HasFocus() ? "font_focus_color" : "font_color";
            break;
    }
    m_block.Set(m_text, ThemeFont("font"), ThemeFontSize("font_size"), ThemeLettering(*this, color));
    return m_block;
}

Vec2 Button::MinimumSize() const {
    const Margins margins = ContentMargins(ThemeStyleBox("normal"));
    const Vec2    text = Shaped().Size();
    Vec2          content = text;
    if (icon) {
        content.x += icon.size.x + (text.x > 0.0f ? ThemeConstant("h_separation", 4.0f) : 0.0f);
        content.y = std::max(content.y, icon.size.y);
    }
    return {content.x + margins.left + margins.right, content.y + margins.top + margins.bottom};
}

void Button::Draw(Canvas &canvas, const Color &modulate) const {
    Rect2 content = DrawSurface(canvas, modulate);
    if (icon) {
        canvas.DrawTexture(icon, {content.x, content.y + std::floor((content.h - icon.size.y) * 0.5f), icon.size.x, icon.size.y},
                           {0.0f, 0.0f, icon.size.x, icon.size.y}, modulate);
        const float used = icon.size.x + ThemeConstant("h_separation", 4.0f);
        content.x += used;
        content.w = std::max(0.0f, content.w - used);
    }
    Shaped().Draw(canvas, content, alignment, VAlign::Center, modulate);
}

// ---- ProgressBar ----

float ProgressBar::Ratio() const {
    if (max_value <= min_value) {
        return 0.0f;
    }
    return std::clamp((value - min_value) / (max_value - min_value), 0.0f, 1.0f);
}

Vec2 ProgressBar::MinimumSize() const {
    const Margins margins = ContentMargins(ThemeStyleBox("background"));
    return {margins.left + margins.right, margins.top + margins.bottom};
}

void ProgressBar::Draw(Canvas &canvas, const Color &modulate) const {
    const Rect2 &rect = GetRect();
    if (const std::shared_ptr<const StyleBox> background = ThemeStyleBox("background")) {
        background->Draw(canvas, rect, modulate);
    }
    const std::shared_ptr<const StyleBox> fill = ThemeStyleBox("fill");
    const float                           ratio = Ratio();
    if (fill == nullptr || ratio <= 0.0f) {
        return;
    }
    Rect2 filled = rect;
    if (vertical) {
        filled.h = rect.h * ratio;
        filled.y = rect.Bottom() - filled.h;
    } else {
        filled.w = rect.w * ratio;
    }
    fill->Draw(canvas, filled, modulate);
}

// ---- ScrollContainer ----

float ScrollContainer::BarWidth() const { return ThemeConstant("bar_width", 6.0f); }

Vec2 ScrollContainer::MinimumSize() const {
    float width = 0.0f;
    for (const Control *child : VisibleChildren()) {
        width = std::max(width, child->CombinedMinimumSize().x);
    }
    return {width + BarWidth(), 0.0f};
}

float ScrollContainer::MaxScroll() const { return std::max(0.0f, m_content_height - GetRect().h); }

void ScrollContainer::LayoutChildren() {
    const std::vector<Control *> children = VisibleChildren();
    if (children.empty()) {
        m_content_height = 0.0f;
        scroll = 0.0f;
        return;
    }
    Control     &content = *children.front();
    const Rect2 &rect = GetRect();
    m_content_height = std::max(content.CombinedMinimumSize().y, rect.h);

    // Follow focus by where the focused control was last laid out, against the content's place then.
    const Control *focused = GetRoot() != nullptr ? GetRoot()->Focused() : nullptr;
    bool           under = false;
    for (const Control *at = focused; at != nullptr; at = at->Parent()) {
        if (at == &content) {
            under = true;
            break;
        }
    }
    if (follow_focus && under && focused != m_followed) {
        m_followed = focused;
        EnsureVisible(*focused);
    } else if (!under) {
        m_followed = nullptr;
    }
    scroll = std::clamp(scroll, 0.0f, MaxScroll());
    const float bar = m_content_height > rect.h ? BarWidth() : 0.0f;
    content.SetRect({rect.x, rect.y - scroll, std::max(0.0f, rect.w - bar), m_content_height});
}

void ScrollContainer::EnsureVisible(const Control &control) {
    const std::vector<Control *> children = VisibleChildren();
    if (children.empty()) {
        return;
    }
    const float top = control.GetRect().y - children.front()->GetRect().y;
    const float bottom = top + control.GetRect().h;
    const float view = GetRect().h;
    if (bottom - top > view || top < scroll) {
        scroll = top;
    } else if (bottom > scroll + view) {
        scroll = bottom - view;
    }
    scroll = std::clamp(scroll, 0.0f, MaxScroll());
}

bool ScrollContainer::GuiInput(const InputEvent &event) {
    const Rect2 &rect = GetRect();
    if (event.kind == InputEvent::Kind::MouseWheel && MaxScroll() > 0.0f) {
        const float was = scroll;
        scroll = std::clamp(scroll - event.wheel * wheel_step, 0.0f, MaxScroll());
        UpdateLayout();
        return scroll != was;
    }
    if (event.kind == InputEvent::Kind::MouseButton && event.pressed && event.button == 1 && MaxScroll() > 0.0f &&
        event.position.x >= rect.Right() - BarWidth()) {
        scroll = std::clamp((event.position.y - rect.y) / std::max(1.0f, rect.h) * m_content_height - rect.h * 0.5f, 0.0f, MaxScroll());
        UpdateLayout();
        return true;
    }
    return false;
}

void ScrollContainer::Draw(Canvas &canvas, const Color &modulate) const {
    const Rect2 &rect = GetRect();
    if (m_content_height <= rect.h) {
        return;
    }
    const float bar = BarWidth();
    const Rect2 track{rect.Right() - bar, rect.y, bar, rect.h};
    const float length = std::max(bar, rect.h * rect.h / m_content_height);
    const Rect2 grabber{track.x, rect.y + (rect.h - length) * (MaxScroll() > 0.0f ? scroll / MaxScroll() : 0.0f), bar, length};
    if (const std::shared_ptr<const StyleBox> box = ThemeStyleBox("scroll")) {
        box->Draw(canvas, track, modulate);
    }
    if (const std::shared_ptr<const StyleBox> box = ThemeStyleBox("grabber")) {
        box->Draw(canvas, grabber, modulate);
    }
}

// ---- ItemList ----

int ItemList::AddItem(std::string text, TextureRef icon) {
    m_items.push_back({.text = std::move(text), .icon = icon, .disabled = false});
    return static_cast<int>(m_items.size()) - 1;
}

void ItemList::Clear() {
    m_items.clear();
    m_blocks.clear();
    m_selected = -1;
    m_first = 0;
}

float ItemList::RowHeight() const {
    const std::shared_ptr<const Font> font = ThemeFont("font");
    return ThemeConstant("row_height", font != nullptr ? font->LineHeight(ThemeFontSize("font_size")) : 24.0f);
}

int ItemList::VisibleRows() const {
    const Rect2 content = Inset(GetRect(), ContentMargins(ThemeStyleBox("panel")));
    return std::max(1, static_cast<int>(std::floor(content.h / std::max(1.0f, RowHeight()))));
}

Vec2 ItemList::MinimumSize() const {
    const Margins margins = ContentMargins(ThemeStyleBox("panel"));
    return {margins.left + margins.right, RowHeight() + margins.top + margins.bottom};
}

void ItemList::Select(int index) {
    if (m_items.empty()) {
        return;
    }
    index = std::clamp(index, 0, static_cast<int>(m_items.size()) - 1);
    if (index == m_selected) {
        return;
    }
    m_selected = index;
    Reveal();
    item_selected.Emit(index);
}

void ItemList::Reveal() {
    const int rows = VisibleRows();
    if (m_selected < m_first) {
        m_first = m_selected;
    } else if (m_selected >= m_first + rows) {
        m_first = m_selected - rows + 1;
    }
    m_first = std::clamp(m_first, 0, std::max(0, static_cast<int>(m_items.size()) - rows));
}

int ItemList::RowAt(Vec2 point) const {
    const Rect2 content = Inset(GetRect(), ContentMargins(ThemeStyleBox("panel")));
    if (!content.Contains(point)) {
        return -1;
    }
    const int row = m_first + static_cast<int>(std::floor((point.y - content.y) / std::max(1.0f, RowHeight())));
    return row < static_cast<int>(m_items.size()) && row < m_first + VisibleRows() ? row : -1;
}

bool ItemList::GuiInput(const InputEvent &event) {
    const int count = static_cast<int>(m_items.size());
    switch (event.kind) {
        case InputEvent::Kind::Action: {
            if (!event.pressed || count == 0) {
                return false;
            }
            if (event.action == Action::Up || event.action == Action::Down) {
                const int next = m_selected + (event.action == Action::Up ? -1 : 1);
                if (m_selected >= 0 && (next < 0 || next >= count)) {
                    return false;
                }
                PlayThemeSound("cursor");
                Select(m_selected < 0 ? 0 : next);
                return true;
            }
            if (event.action == Action::Accept && !event.repeat && m_selected >= 0) {
                if (m_items[static_cast<std::size_t>(m_selected)].disabled) {
                    PlayThemeSound("refused");
                    return true;
                }
                PlayThemeSound("activate");
                item_activated.Emit(m_selected);
                return true;
            }
            return false;
        }
        case InputEvent::Kind::MouseMotion: {
            const int row = RowAt(event.position);
            if (row >= 0 && row != m_selected) {
                PlayThemeSound("cursor");
                Select(row);
            }
            return row >= 0;
        }
        case InputEvent::Kind::MouseButton: {
            const int row = RowAt(event.position);
            if (!event.pressed || event.button != 1 || row < 0) {
                return false;
            }
            Select(row);
            if (m_items[static_cast<std::size_t>(row)].disabled) {
                PlayThemeSound("refused");
                return true;
            }
            PlayThemeSound("activate");
            item_activated.Emit(row);
            return true;
        }
        case InputEvent::Kind::MouseWheel: {
            const int was = m_first;
            m_first = std::clamp(m_first - static_cast<int>(event.wheel), 0, std::max(0, count - VisibleRows()));
            return m_first != was;
        }
    }
    return false;
}

void ItemList::Draw(Canvas &canvas, const Color &modulate) const {
    const std::shared_ptr<const StyleBox> panel = ThemeStyleBox("panel");
    if (panel != nullptr) {
        panel->Draw(canvas, GetRect(), modulate);
    }
    const Rect2 content = Inset(GetRect(), ContentMargins(panel));
    const float row_height = RowHeight();
    const float icon_gap = ThemeConstant("icon_separation", 4.0f);
    const std::shared_ptr<const Font> font = ThemeFont("font");
    const float                       size = ThemeFontSize("font_size");
    m_blocks.resize(m_items.size());
    const int last = std::min(static_cast<int>(m_items.size()), m_first + VisibleRows());
    for (int i = m_first; i < last; i++) {
        const Item &item = m_items[static_cast<std::size_t>(i)];
        Rect2       row{content.x, content.y + static_cast<float>(i - m_first) * row_height, content.w, row_height};
        if (i == m_selected) {
            if (const std::shared_ptr<const StyleBox> selected = ThemeStyleBox("selected")) {
                selected->Draw(canvas, row, modulate);
            }
            if (HasFocus()) {
                if (const std::shared_ptr<const StyleBox> cursor = ThemeStyleBox("cursor")) {
                    cursor->Draw(canvas, row, modulate);
                }
            }
        }
        if (item.icon) {
            canvas.DrawTexture(item.icon, {row.x, row.y + std::floor((row.h - item.icon.size.y) * 0.5f), item.icon.size.x, item.icon.size.y},
                               {0.0f, 0.0f, item.icon.size.x, item.icon.size.y}, modulate);
            row.x += item.icon.size.x + icon_gap;
            row.w = std::max(0.0f, row.w - item.icon.size.x - icon_gap);
        }
        const std::string_view color = item.disabled ? "font_disabled_color" : i == m_selected ? "font_selected_color" : "font_color";
        TextBlock             &block = m_blocks[static_cast<std::size_t>(i)];
        block.Set(item.text, font, size, ThemeLettering(*this, color));
        block.Draw(canvas, row, HAlign::Left, VAlign::Center, modulate);
    }
}

} // namespace dc::ui::node
