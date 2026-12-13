#include "ui/node/retail.hpp"

#include <algorithm>
#include <cmath>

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

void RetailWindowBox::Draw(Canvas &, const Rect2 &rect, const Color &modulate) const {
    const int alpha = GameAlpha(modulate);
    if (alpha <= 0) {
        return;
    }
    game::MenuTextureReload(detail::kMessageTextureBlock);
    TrackerWindow::Draw(IntRect(rect), alpha, preset);
}

void RetailStayFrame::Draw(Canvas &, const Rect2 &rect, const Color &modulate) const {
    const int alpha = GameAlpha(modulate);
    if (alpha <= 0) {
        return;
    }
    const Rect frame = IntRect({rect.x - grow.left, rect.y - grow.top, rect.w + grow.left + grow.right, rect.h + grow.top + grow.bottom});
    game::setbilinear(0);
    game::MenuTextureReload(game::BtlMenuReadBlock);
    game::StayTex = detail::FindMenuTexture("stayframe", game::StayTex);
    if (game::StayTex != nullptr) {
        game::DrawMenuWaku(static_cast<float>(frame.x), static_cast<float>(frame.y), frame.w, frame.h, 0, game::StayTex, alpha);
    }
}

void PlateButton::Draw(Canvas &canvas, const Color &modulate) const {
    const int alpha = GameAlpha(modulate);
    if (alpha <= 0) {
        return;
    }
    ButtonStyle drawn = style;
    drawn.pressed = lit;
    BevelButton::Draw(IntRect(GetRect()), text, drawn, alpha);
    if (HasFocus()) {
        if (const std::shared_ptr<const StyleBox> focus = ThemeStyleBox("focus")) {
            focus->Draw(canvas, GetRect(), modulate);
        }
    }
}

void MenuHand::Draw(Canvas &, const Color &modulate) const {
    const Control *focused = GetRoot() != nullptr ? GetRoot()->Focused() : nullptr;
    const int      alpha = GameAlpha(modulate);
    if (focused == nullptr || alpha <= 0) {
        return;
    }
    Cursor &cursor = m_kept != nullptr ? *m_kept : m_own;
    cursor.SetTarget(focused->GetRect().x + offset.x, focused->GetRect().y + offset.y);
    cursor.Draw(alpha);
}

} // namespace dc::ui::node
