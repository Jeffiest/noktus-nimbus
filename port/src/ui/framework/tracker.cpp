#include "ui/framework/tracker.hpp"

#include <string>
#include <utility>

#include "gamepad.hpp"
#include "localize/localize.hpp"
#include "menu_draw.hpp"
#include "menuetc.hpp"
#include "snd.hpp"
#include "ui/framework/surfaces.hpp"
#include "ui/framework/text.hpp"
#include "ui/node/game_font.hpp"
#include "ui/node/render_canvas.hpp"

namespace dc::ui {

using namespace dc::game;
using namespace dc::localize;

namespace {

// The layout the journal's chest tracker was drawn with, which every tracker keeps.
constexpr float kHeaderScale = 0.92f;
constexpr float kBodyScale = 0.84f;
constexpr int   kLeftPaneX = 92;
constexpr int   kDividerX = 258;
constexpr int   kRightPaneX = 274;
constexpr int   kLabelX = kRightPaneX + 32;
constexpr int   kCountX = 460;
constexpr int   kListY = 156;
constexpr int   kRowSpacing = 25;
constexpr int   kCursorX = 48;

} // namespace

using node::AddGameLabel;

namespace {

void Recolor(node::Label &label, u32 color) {
    node::Lettering lettering = label.label_settings.value_or(node::Lettering{});
    lettering.color = node::GameTextColor(color);
    label.label_settings = lettering;
}

void Clear(node::Control &parent) {
    while (parent.ChildCount() > 0) {
        parent.RemoveChild(parent.Child(0));
    }
}

} // namespace

Tracker::Tracker() {
    node::Control &content = m_root.Content();
    content.theme = node::PortScreenTheme();

    node::Panel &paper = content.Add<node::Panel>();
    paper.Overrides().SetStyleBox("Panel", "panel", std::make_shared<node::RetailWindowBox>(WindowPreset::Paper));
    paper.SetPlace({64.0f, 91.0f}, {512.0f, 262.0f});
    m_banner = &content.Add<node::StoneBanner>();
    m_banner->SetPlace({150.0f, 74.0f}, {340.0f, 28.0f});
    content.Add<node::RetailDivider>(true).SetPlace({static_cast<float>(kDividerX), 132.0f}, {0.0f, 338.0f - 132.0f});
    content.Add<node::RetailDivider>(false).SetPlace({84.0f, 285.0f}, {static_cast<float>(kDividerX - 10 - 84), 0.0f});
    content.Add<node::RetailDivider>(false).SetPlace({static_cast<float>(kRightPaneX), 285.0f}, {static_cast<float>(542 - kRightPaneX), 0.0f});

    m_filter = &AddGameLabel(content, {}, 320.0f, 108.0f, kBodyScale, ColorYellow, node::HAlign::Center);
    m_groups_heading = &AddGameLabel(content, {}, kLeftPaneX, 132.0f, kHeaderScale, ColorYellow);
    m_groups = &content.Add<node::Control>();
    m_groups->mouse_filter = node::MouseFilter::Ignore;
    m_all_label = &AddGameLabel(content, {}, kLeftPaneX, 287.0f, kHeaderScale, ColorGold);
    m_all = &content.Add<node::TallyCounter>(kBodyScale);
    m_all->SetPlace({static_cast<float>(kLeftPaneX), 316.0f}, {});

    m_right = &content.Add<node::Control>();
    m_right->mouse_filter = node::MouseFilter::Ignore;
    m_breakdown = &AddGameLabel(*m_right, {}, kRightPaneX, 132.0f, kHeaderScale, ColorYellow);
    m_rows = &m_right->Add<node::Control>();
    m_rows->mouse_filter = node::MouseFilter::Ignore;
    m_group_label = &AddGameLabel(*m_right, {}, kRightPaneX, 287.0f, kHeaderScale, ColorYellow);
    m_group = &m_right->Add<node::TallyCounter>(kBodyScale);
    m_group->SetPlace({static_cast<float>(kCountX), 287.0f}, {});
    m_progress = &m_right->Add<node::RetailProgressBar>();
    m_progress->SetPlace({static_cast<float>(kRightPaneX), 314.0f}, {268.0f, 22.0f});
    m_progress->style.text_scale = 0.76f;
    m_controls = &AddGameLabel(*m_right, {}, 320.0f, 418.0f, 1.0f, ColorWhite, node::HAlign::Center);
    m_brackets = &m_right->Add<node::RetailBrackets>();
    m_hand = &m_right->Add<node::MenuHand>(&m_cursor, node::Vec2{static_cast<float>(kCursorX - kLeftPaneX), -2.0f});
}

void Tracker::Open(TrackerSource source) {
    m_source = std::move(source);
    m_selected = 0;
    m_cursor.SnapTo(static_cast<float>(kCursorX), static_cast<float>(kListY - 2));
}

int Tracker::Groups() const {
    return m_source.group_count ? m_source.group_count() : 0;
}

Rect Tracker::GroupRect(int group) const {
    return Rect(84, kListY - 4 + (group * kRowSpacing), 164, kRowSpacing);
}

Rect Tracker::FilterRect() const {
    return m_source.filter_on.empty() ? Rect() : Rect(180, 100, 280, 28);
}

void Tracker::HandlePointer(float x, float y) {
    for (int group = 0; group < Groups(); group++) {
        if (GroupRect(group).Contains(x, y)) {
            if (group != m_selected) {
                m_selected = group;
                ComMenuSePlay(MENU_SOUND_CURSOR);
            }
            return;
        }
    }
    if (FilterRect().Contains(x, y)) {
        m_filtered = !m_filtered;
        ComMenuSePlay(MENU_SOUND_CONFIRM);
    }
}

bool Tracker::HandleKey() {
    const int groups = Groups();
    if (GamePad.Down(PAD_CIRCLE)) {
        ComMenuSePlay(MENU_SOUND_REFUSE);
        return true;
    }
    if (GamePad.Down(PAD_UP) && groups > 0) {
        if (--m_selected < 0) {
            m_selected = groups - 1;
        }
        ComMenuSePlay(MENU_SOUND_CURSOR);
    }
    if (GamePad.Down(PAD_DOWN) && groups > 0) {
        if (++m_selected >= groups) {
            m_selected = 0;
        }
        ComMenuSePlay(MENU_SOUND_CURSOR);
    }
    if (GamePad.Down(PAD_CROSS | PAD_SQUARE) && !m_source.filter_on.empty()) {
        m_filtered = !m_filtered;
        ComMenuSePlay(MENU_SOUND_CONFIRM);
    }
    return false;
}

void Tracker::Draw() {
    const int groups = Groups();

    m_banner->title = m_source.title;
    m_filter->visible = !m_source.filter_on.empty();
    if (m_filter->visible) {
        m_filter->SetText(m_filtered ? m_source.filter_on : m_source.filter_off);
        Recolor(*m_filter, m_filtered ? ColorYellow : ColorWhite);
    }
    m_groups_heading->SetText(m_source.groups_heading);

    // The groups, the chosen one bright and the others faded; one not reached yet grey.
    while (m_groups->ChildCount() > static_cast<std::size_t>(groups)) {
        m_groups->RemoveChild(m_groups->Child(m_groups->ChildCount() - 1));
    }
    while (m_groups->ChildCount() < static_cast<std::size_t>(groups)) {
        const int group = static_cast<int>(m_groups->ChildCount());
        AddGameLabel(*m_groups, {}, kLeftPaneX, static_cast<float>(kListY + (group * kRowSpacing)), kBodyScale, ColorWhite);
    }
    TrackerTally all;
    for (int group = 0; group < groups; group++) {
        auto      &label = static_cast<node::Label &>(m_groups->Child(static_cast<std::size_t>(group)));
        const bool selected = group == m_selected;
        const bool locked = m_source.group_locked && m_source.group_locked(group);
        label.SetText(m_source.group_name(group));
        Recolor(label, locked ? ColorGrey : (selected ? ColorYellow : ColorWhite));
        label.modulate.a = selected ? 1.0f : 0x58 / 128.0f;

        const TrackerTally tally = m_source.tally(group, m_filtered);
        all.done += tally.done;
        all.total += tally.total;
    }
    m_all_label->SetText(m_source.all_label);
    m_all->Set(all.done, all.total);

    m_right->visible = groups > 0;
    m_hand->target = nullptr;
    if (groups > 0) {
        m_breakdown->SetText(LocalizeFormat(m_source.breakdown, {m_source.group_name(m_selected)}));

        Clear(*m_rows);
        int row_y = kListY;
        for (const TrackerRow &row : m_source.rows(m_selected, m_filtered)) {
            node::ItemLabel &line = m_rows->Add<node::ItemLabel>(row.item_no, row.label);
            line.icon_size = 20.0f;
            line.SetPlace({static_cast<float>(kRightPaneX), static_cast<float>(row_y)}, {});
            line.Overrides().SetFontSize("Label", "font_size", kBodyScale);
            line.label_settings = node::Lettering{};
            line.text_indent = static_cast<float>(kLabelX - kRightPaneX);
            node::TallyCounter &count = m_rows->Add<node::TallyCounter>(kBodyScale);
            count.SetPlace({static_cast<float>(kCountX), static_cast<float>(row_y)}, {});
            count.Set(row.tally.done, row.tally.total);
            row_y += kRowSpacing;
        }

        const TrackerTally tally = m_source.tally(m_selected, m_filtered);
        m_group_label->SetText(m_source.group_label);
        m_group->Set(tally.done, tally.total);
        const int percent = tally.total > 0 ? (tally.done * 100) / tally.total : 0;
        m_progress->progress = tally.total > 0 ? static_cast<float>(tally.done) / static_cast<float>(tally.total) : 0.0f;
        m_progress->text = LocalizeFormat(m_source.progress, {std::to_string(percent)});
        m_controls->SetText(m_source.controls);

        const int selected_y = kListY + (m_selected * kRowSpacing);
        m_brackets->SetPlace({static_cast<float>(kLeftPaneX - 4), static_cast<float>(selected_y - 1)}, {152.0f, 22.0f});
        m_hand->target = m_selected >= 0 && m_selected < groups ? &m_groups->Child(static_cast<std::size_t>(m_selected)) : nullptr;
    }

    m_root.Layout();
    node::RenderCanvas canvas;
    m_root.Draw(canvas);
}

} // namespace dc::ui
