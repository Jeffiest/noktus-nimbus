#include "ui/node/retail.hpp"

#include <algorithm>
#include <cmath>

#include "menu_tree.hpp"
#include "text/caption_text.hpp"
#include "ui/framework/internal.hpp"
#include "ui/framework/surfaces.hpp"
#include "ui/node/game_font.hpp"
#include "ui/node/root.hpp"

namespace dc::ui::node {

namespace {

Rect IntRect(const Rect2 &rect) {
    return {static_cast<int>(std::floor(rect.x)), static_cast<int>(std::floor(rect.y)), static_cast<int>(std::lround(rect.w)),
            static_cast<int>(std::lround(rect.h))};
}

} // namespace

Label &AddGameLabel(Control &parent, std::string text, float x, float y, float scale, u32 color, HAlign align) {
    Label &label = parent.Add<Label>(std::move(text));
    label.SetPlace({x, y}, {});
    label.horizontal_alignment = align;
    label.grow_horizontal = align == HAlign::Left ? GrowDirection::End : align == HAlign::Center ? GrowDirection::Both : GrowDirection::Begin;
    label.Overrides().SetFontSize("Label", "font_size", scale);
    Lettering lettering;
    lettering.color = GameTextColor(color);
    label.label_settings = lettering;
    return label;
}

int GameAlpha(const Color &modulate) { return static_cast<int>(std::clamp(std::lround(modulate.a * 128.0f), 0L, 128L)); }

std::shared_ptr<const Theme> RetailTheme() {
    static const std::shared_ptr<const Theme> theme = [] {
        auto       made = std::make_shared<Theme>();
        const auto font = std::make_shared<GameFont>();
        for (const char *type : {"Label", "Button", "ItemList", "PlateButton"}) {
            made->SetFont(type, "font", font);
            made->SetColor(type, "font_color", GameTextColor(ColorWhite));
        }
        made->SetColor("ItemList", "font_selected_color", GameTextColor(ColorWhite));
        made->SetColor("ItemList", "font_disabled_color", GameTextColor(ColorGrey));
        made->SetColor("Button", "font_disabled_color", GameTextColor(ColorGrey));
        made->SetSound("Button", "pressed", "menu_confirm");
        made->SetSound("PlateButton", "pressed", "menu_confirm");
        made->SetSound("ItemList", "cursor", "menu_cursor");
        made->SetSound("ItemList", "activate", "menu_confirm");
        made->SetSound("ItemList", "refused", "menu_refuse");
        // The frame retail puts round a chosen plate: 14 out on the left, 6 up, 2 in on the right and 10 up from the bottom.
        made->SetStyleBox("PlateButton", "focus", std::make_shared<RetailStayFrame>(Margins{14.0f, 6.0f, -2.0f, -10.0f}));
        return made;
    }();
    return theme;
}

std::shared_ptr<const Theme> PortScreenTheme() {
    static const std::shared_ptr<const Theme> theme = [] {
        auto       made = std::make_shared<Theme>();
        const auto font = std::make_shared<GameFont>(FontWeight::Normal, true);
        for (const char *type : {"Label", "Button", "ItemList", "PlateButton"}) {
            made->SetFont(type, "font", font);
        }
        made->fallback = RetailTheme();
        return made;
    }();
    return theme;
}

void RetailWindowBox::Draw(Canvas &canvas, const Rect2 &rect, const Color &modulate) const {
    const int alpha = GameAlpha(modulate);
    if (alpha <= 0) {
        return;
    }
    if (ready_text_first) {
        game::MenuTextureReload(detail::kMessageTextureBlock);
    }
    const Rect box = IntRect(rect);
    TrackerWindow::Draw(canvas, box.x, box.y, box.w, box.h, alpha, preset);
}

void StoneBanner::Draw(Canvas &canvas, const Color &modulate) const {
    const int alpha = GameAlpha(modulate);
    if (alpha > 0) {
        TrackerWindow::DrawStoneBanner(canvas, IntRect(GetRect()), alpha, brightness, title, title_style);
    }
}

void RetailDivider::Draw(Canvas &canvas, const Color &modulate) const {
    const int  alpha = GameAlpha(modulate);
    const Rect rect = IntRect(GetRect());
    if (alpha <= 0) {
        return;
    }
    if (vertical) {
        Divider::DrawVertical(canvas, rect.x, rect.y, rect.y + rect.h, alpha);
    } else {
        Divider::DrawHorizontal(canvas, rect.x, rect.x + rect.w, rect.y, alpha);
    }
}

TallyCounter::TallyCounter(float size) {
    mouse_filter = MouseFilter::Ignore;
    // DrawCounter's places: "[" from the left, the count's right edge at 28, "/" centred on 38, the total's right edge at 73, "]" ending at 82.
    struct Part {
        float         x;
        HAlign        align;
        GrowDirection grow;
    };
    static constexpr std::array<Part, 5> kParts = {{
        {0.0f, HAlign::Left, GrowDirection::End},
        {28.0f, HAlign::Right, GrowDirection::Begin},
        {38.0f, HAlign::Center, GrowDirection::Both},
        {73.0f, HAlign::Right, GrowDirection::Begin},
        {82.0f, HAlign::Right, GrowDirection::Begin},
    }};
    for (std::size_t i = 0; i < kParts.size(); i++) {
        Label &part = Add<Label>();
        part.SetPlace({kParts[i].x, 0.0f}, {});
        part.horizontal_alignment = kParts[i].align;
        part.grow_horizontal = kParts[i].grow;
        part.Overrides().SetFontSize("Label", "font_size", size);
        m_parts[i] = &part;
    }
    m_parts[0]->SetText("[");
    m_parts[2]->SetText("/");
    m_parts[4]->SetText("]");
}

void TallyCounter::Set(int done, int total) {
    const Color color = GameTextColor(done == total && total > 0 ? ColorGold : ColorWhite);
    m_parts[1]->SetText(std::to_string(done));
    m_parts[3]->SetText(std::to_string(total));
    for (Label *part : m_parts) {
        Lettering lettering;
        lettering.color = color;
        part->label_settings = lettering;
    }
}

void RetailList::LayoutChildren() {
    const int count = Count();
    m_list.EnsureVisible(count);
    const int first = m_list.FirstRow();
    const int shown = std::min(m_list.GetConfig().visible_rows, count - first);
    for (int i = 0; i < count; i++) {
        Control  &row = Child(static_cast<std::size_t>(i));
        const int slot = i - first;
        row.visible = slot >= 0 && slot < shown;
        if (row.visible) {
            const Rect place = m_list.GetVisibleRowRect(slot);
            row.SetRect({static_cast<float>(place.x), static_cast<float>(place.y), static_cast<float>(place.w), static_cast<float>(place.h)});
        }
    }
}

void RetailList::DrawOver(Canvas &canvas, const Color &modulate) const {
    const int alpha = GameAlpha(modulate);
    if (alpha > 0) {
        m_list.Draw(canvas, Count(), {}, alpha);
    }
}

void RetailStayFrame::Draw(Canvas &canvas, const Rect2 &rect, const Color &modulate) const {
    const int alpha = GameAlpha(modulate);
    if (alpha <= 0) {
        return;
    }
    const Rect frame = IntRect({rect.x - grow.left, rect.y - grow.top, rect.w + grow.left + grow.right, rect.h + grow.top + grow.bottom});
    game::setbilinear(0);
    const detail::ScopedCanvasFilter nearest(canvas, TextureFilter::Nearest);
    game::MenuTextureReload(game::BtlMenuReadBlock);
    game::StayTex = detail::FindMenuTexture("stayframe", game::StayTex);
    if (game::StayTex != nullptr) {
        detail::DrawTreeOn(canvas, [&](Control &parent) {
            game::AddMenuWaku(parent, static_cast<float>(frame.x), static_cast<float>(frame.y), frame.w, frame.h, 0, game::StayTex, alpha);
        });
    }
}

void PlateButton::Draw(Canvas &canvas, const Color &modulate) const {
    const int alpha = GameAlpha(modulate);
    if (alpha <= 0) {
        return;
    }
    ButtonStyle drawn = style;
    drawn.pressed = lit;
    BevelButton::Draw(canvas, IntRect(GetRect()), text, drawn, alpha);
    if (HasFocus()) {
        if (const std::shared_ptr<const StyleBox> focus = ThemeStyleBox("focus")) {
            focus->Draw(canvas, GetRect(), modulate);
        }
    }
}

Vec2 ItemLabel::MinimumSize() const {
    const Vec2 text_size = Shaped().Size();
    return {text_indent + text_size.x, std::max(icon_size, text_size.y)};
}

const TextBlock &ItemLabel::Shaped() const {
    m_block.Set(text, ThemeFont("font"), ThemeFontSize("font_size"), label_settings.value_or(ThemeLettering(*this)));
    return m_block;
}

void ItemLabel::Draw(Canvas &canvas, const Color &modulate) const {
    const int   alpha = GameAlpha(modulate);
    const Rect2 &rect = GetRect();
    if (alpha <= 0) {
        return;
    }
    const bool icon = item_no >= 0 && ItemIcon::Draw(canvas, item_no, static_cast<int>(rect.x + icon_offset.x),
                                                     static_cast<int>(rect.y + icon_offset.y), static_cast<int>(icon_size), alpha);
    const float indent = icon ? text_indent : 0.0f;
    Shaped().Draw(canvas, {rect.x + indent, rect.y, std::max(0.0f, rect.w - indent), rect.h}, HAlign::Left, VAlign::Top, modulate);
}

void RetailScrollBar::Draw(Canvas &canvas, const Color &modulate) const {
    const int  alpha = GameAlpha(modulate);
    const Rect rect = IntRect(GetRect());
    if (alpha <= 0) {
        return;
    }
    if (ready_block >= 0) {
        game::MenuTextureReload(ready_block);
    }
    m_bar.Draw(canvas, rect.x, rect.y, rect.h, total, shown, first, alpha);
}

void RetailProgressBar::Draw(Canvas &canvas, const Color &modulate) const {
    const int alpha = GameAlpha(modulate);
    if (alpha > 0) {
        ui::ProgressBar::Draw(canvas, IntRect(GetRect()), progress, text, style, alpha);
    }
}

void RetailBrackets::Draw(Canvas &canvas, const Color &modulate) const {
    const int alpha = GameAlpha(modulate);
    if (alpha <= 0) {
        return;
    }
    if (ready_block >= 0) {
        game::MenuTextureReload(ready_block);
    }
    (m_kept != nullptr ? *m_kept : m_own).Draw(canvas, IntRect(GetRect()), alpha);
}

void RetailTabPlate::Draw(Canvas &canvas, const Color &modulate) const {
    const int  alpha = GameAlpha(modulate);
    const Rect rect = IntRect(GetRect());
    if (alpha > 0) {
        TabPlate::Draw(canvas, rect.x, rect.x + rect.w, rect.y, alpha);
    }
}

void MenuHand::Draw(Canvas &canvas, const Color &modulate) const {
    const Control *focused = target != nullptr ? target : GetRoot() != nullptr ? GetRoot()->Focused() : nullptr;
    const int      alpha = GameAlpha(modulate);
    if ((focused == nullptr && !point) || alpha <= 0) {
        return;
    }
    Cursor &cursor = m_kept != nullptr ? *m_kept : m_own;
    if (takes_pointer) {
        if (pointer) {
            cursor.SetPointer(pointer->x, pointer->y);
        } else {
            cursor.ClearPointer();
        }
    }
    if (point) {
        cursor.PointAt(point->x, point->y);
        cursor.Draw(canvas, alpha);
        return;
    }
    cursor.SetTarget(focused->GetRect().x + offset.x, focused->GetRect().y + offset.y);
    cursor.Draw(canvas, alpha);
}

void CaptionTitle::Draw(Canvas &canvas, const Color &modulate) const {
    const Rect2 &rect = GetRect();
    bool drawn = false;
    detail::TextOn(canvas, [&] {
        drawn = ::dc::text::caption::DrawTitle(text, static_cast<int>(rect.x), static_cast<int>(rect.y), left, right, top, bottom, space, {},
                                               GameAlpha(modulate));
    });
    if (drawn) {
        return;
    }
    canvas.DrawTexture(painted, rect, painted_region, modulate);
}

namespace {

// The digits of a number, last first, as DrawMenuNumber counts them (GetNumberKeta): one for 0.
int DigitCount(int number) {
    int count = 1;
    while (number >= 10) {
        number /= 10;
        count++;
    }
    return count;
}

} // namespace

int SpriteNumber::Left() const {
    const int width = static_cast<int>(digits.w);
    return static_cast<int>(GetRect().Right()) - DigitCount(number) * (width - overlap);
}

void SpriteNumber::Draw(Canvas &canvas, const Color &modulate) const {
    const Rect2 &rect = GetRect();
    const int    width = static_cast<int>(digits.w);
    const int    top = static_cast<int>(clip_top);
    const int    bottom = static_cast<int>(clip_bottom);
    int          x = static_cast<int>(rect.Right());
    int          value = number;
    for (int count = DigitCount(number); count > 0; count--) {
        x -= width - overlap;
        int y = static_cast<int>(rect.y);
        int source_y = static_cast<int>(digits.y + frame_step.y * static_cast<float>(frame));
        int height = static_cast<int>(digits.h);
        // MenuTextureClip.
        if (y < top && y + height > top) {
            height = y + height - top;
            source_y += top - y;
            y = top;
        }
        if (y < bottom && y + height > bottom) {
            height = bottom - y;
        }
        const float source_x = digits.x + frame_step.x * static_cast<float>(frame) + static_cast<float>(width * (value % 10));
        const Rect2 dest{static_cast<float>(x), static_cast<float>(y), static_cast<float>(width), static_cast<float>(height - 1)};
        const Rect2 source{source_x, static_cast<float>(source_y), static_cast<float>(width), static_cast<float>(height)};
        if (sprite_call == SpriteCall::Menu) {
            canvas.DrawTexture(picture, dest, source, modulate);
        } else {
            canvas.DrawTextureAs(picture, dest, source, modulate, sprite_call);
        }
        value /= 10;
    }
}

} // namespace dc::ui::node
