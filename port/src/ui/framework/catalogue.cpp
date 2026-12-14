#include "ui/framework/catalogue.hpp"

#include <algorithm>
#include <format>
#include <string>
#include <utility>

#include "gamepad.hpp"
#include "localize/localize.hpp"
#include "menu_draw.hpp"
#include "menuetc.hpp"
#include "snd.hpp"
#include "ui/framework/surfaces.hpp"
#include "ui/framework/text.hpp"
#include "ui/framework/widgets.hpp"
#include "ui/node/game_font.hpp"
#include "ui/node/render_canvas.hpp"

namespace dc::ui {

using namespace dc::game;
using namespace dc::localize;

namespace {

// The tracker's paper, banner and panes, so the two read as one family.
constexpr float kHeaderScale = 0.92f;
constexpr float kBodyScale = 0.84f;
constexpr float kPageScale = 0.78f;
constexpr int   kLeftPaneX = 92;
constexpr int   kDividerX = 258;
constexpr int   kRightPaneX = 274;
constexpr int   kRightPaneRight = 542;
constexpr int   kRightPaneWidth = kRightPaneRight - kRightPaneX;
constexpr int   kListY = 156;
constexpr int   kListWidth = 136;
constexpr int   kRowSpacing = 25;
constexpr int   kVisibleRows = 5;
constexpr int   kLineSpacing = 20;
constexpr int   kPageLineSpacing = 18;
constexpr int   kDetailBottom = 338;
// Each end of the page indicator, "< 1/3 >", right-aligned on the page title's line.
constexpr int kArrowWidth = 14;
// As the battle menu's captions do, a long label is squeezed rather than cut, but no further than this.
constexpr float kLeastSqueeze = 0.62f;

} // namespace

using node::AddGameLabel;

Catalogue::Catalogue() {
    node::Control &content = m_root.Content();
    content.theme = node::PortScreenTheme();

    node::Panel &paper = content.Add<node::Panel>();
    paper.Overrides().SetStyleBox("Panel", "panel", std::make_shared<node::RetailWindowBox>(WindowPreset::Paper));
    paper.SetPlace({64.0f, 91.0f}, {512.0f, 262.0f});
    m_banner = &content.Add<node::StoneBanner>();
    m_banner->SetPlace({150.0f, 74.0f}, {340.0f, 28.0f});
    content.Add<node::RetailDivider>(true).SetPlace({static_cast<float>(kDividerX), 132.0f}, {0.0f, 338.0f - 132.0f});
    m_list_heading = &AddGameLabel(content, {}, kLeftPaneX, 132.0f, kHeaderScale, ColorYellow);

    ListViewConfig config;
    config.bounds = Rect(kLeftPaneX, kListY, kListWidth, kRowSpacing * kVisibleRows);
    config.row_height = 20;
    config.row_stride = kRowSpacing;
    config.visible_rows = kVisibleRows;
    config.wrap_navigation = true;
    m_list = &content.Add<node::RetailList>(config);

    m_summary = &content.Add<node::Control>();
    m_summary->mouse_filter = node::MouseFilter::Ignore;
    m_summary->Add<node::RetailDivider>(false).SetPlace({84.0f, 285.0f}, {static_cast<float>(kDividerX - 10 - 84), 0.0f});
    m_summary_label = &AddGameLabel(*m_summary, {}, kLeftPaneX, 287.0f, kHeaderScale, ColorGold);
    m_tally = &m_summary->Add<node::TallyCounter>(kBodyScale);
    m_tally->SetPlace({static_cast<float>(kLeftPaneX), 316.0f}, {});

    m_detail = &content.Add<node::Control>();
    m_detail->mouse_filter = node::MouseFilter::Ignore;
    m_controls = &AddGameLabel(content, {}, 320.0f, 418.0f, 1.0f, ColorWhite, node::HAlign::Center);
}

void Catalogue::Open(CatalogueSource source) {
    m_source = std::move(source);
    SyncRows(false);
    m_list->List().Reset(0);
    m_page = 0;
    m_page_entry = 0;
}

int Catalogue::Count() const {
    return m_source.count ? m_source.count() : 0;
}

int Catalogue::Pages() const {
    return Count() > 0 ? static_cast<int>(m_source.detail(Selected()).pages.size()) : 0;
}

int Catalogue::EntryAt(float x, float y) const {
    return m_list->List().HitTest(x, y, Count());
}

Rect Catalogue::PageArrowRect(int direction) const {
    if (m_indicator.Empty()) {
        return {};
    }
    // The arrows are the indicator's ends, with a little room around them for the hand.
    return direction < 0 ? Rect(m_indicator.x - 6, m_indicator.y - 4, kArrowWidth + 6, m_indicator.h + 8)
                         : Rect(m_indicator.Right() - kArrowWidth, m_indicator.y - 4, kArrowWidth + 6, m_indicator.h + 8);
}

void Catalogue::TurnPage(int direction) {
    const int pages = Pages();
    if (pages < 2) {
        return;
    }
    m_page = (m_page + direction + pages) % pages;
    ComMenuSePlay(MENU_SOUND_CURSOR);
}

bool Catalogue::HandleKey() {
    if (GamePad.Down(PAD_CIRCLE)) {
        ComMenuSePlay(MENU_SOUND_REFUSE);
        return true;
    }
    SyncRows(false);
    m_list->HandleInput();
    if (Selected() != m_page_entry) {
        m_page_entry = Selected();
        m_page = 0;
    }
    if (GamePad.Down(PAD_LEFT)) {
        TurnPage(-1);
    } else if (GamePad.Down(PAD_RIGHT)) {
        TurnPage(1);
    }
    return false;
}

void Catalogue::SyncRows(bool contents) {
    const int count = Count();
    while (m_list->Count() > count) {
        m_list->RemoveChild(m_list->Child(m_list->ChildCount() - 1));
    }
    m_rows.resize(static_cast<std::size_t>(count));
    while (m_list->Count() < count) {
        node::Label &added = m_list->Add<node::Label>();
        added.Overrides().SetFontSize("Label", "font_size", kBodyScale);
        m_rows[static_cast<std::size_t>(m_list->Count() - 1)] = {.label = {}, .color = 0};
    }
    if (!contents) {
        return;
    }
    // Only the rows in view are asked for, as the list drew them before it was a tree.
    ListView &list = m_list->List();
    list.EnsureVisible(count);
    const int   first = list.FirstRow();
    const int   last = std::min(count, first + list.GetConfig().visible_rows);
    const float row_width = static_cast<float>(list.GetVisibleRowRect(0).w);
    for (int index = first; index < last; index++) {
        auto                &row = static_cast<node::Label &>(m_list->Child(static_cast<std::size_t>(index)));
        const CatalogueEntry entry = m_source.entry(index);
        RowKey              &key = m_rows[static_cast<std::size_t>(index)];
        if (key.label == entry.label && key.color == entry.color && row.label_settings) {
            continue;
        }
        key = {.label = entry.label, .color = entry.color};
        // As the battle menu's captions do, a long label is squeezed rather than cut, but no further than kLeastSqueeze.
        node::Lettering lettering;
        lettering.color = node::GameTextColor(entry.color);
        row.SetText(entry.label);
        row.label_settings = lettering;
        const float width = row.CombinedMinimumSize().x;
        if (width > row_width) {
            lettering.xscale = std::max(kLeastSqueeze, row_width / width);
            row.label_settings = lettering;
        }
    }
}

void Catalogue::BuildDetail() {
    while (m_detail->ChildCount() > 0) {
        m_detail->RemoveChild(m_detail->Child(0));
    }
    m_indicator = {};
    if (Count() <= 0) {
        return;
    }
    const CatalogueDetail detail = m_source.detail(Selected());
    AddGameLabel(*m_detail, detail.heading, kRightPaneX, 132.0f, kHeaderScale, ColorYellow);

    int y = 158;
    for (const std::string &line : WrapText(detail.status, kRightPaneWidth, kBodyScale)) {
        AddGameLabel(*m_detail, line, kRightPaneX, static_cast<float>(y), kBodyScale, detail.status_color);
        y += kLineSpacing;
    }

    const int pages = static_cast<int>(detail.pages.size());
    if (pages <= 0) {
        return;
    }
    const CataloguePage &page = detail.pages[std::clamp(m_page, 0, pages - 1)];
    y += kLineSpacing / 2;
    AddGameLabel(*m_detail, page.title, kRightPaneX, static_cast<float>(y), kBodyScale, ColorGold);
    if (pages > 1) {
        node::Label &indicator = AddGameLabel(*m_detail, std::format("< {}/{} >", std::clamp(m_page, 0, pages - 1) + 1, pages), kRightPaneRight,
                                          static_cast<float>(y), kBodyScale, ColorYellow, node::HAlign::Right);
        const int width = static_cast<int>(indicator.CombinedMinimumSize().x);
        m_indicator = Rect(kRightPaneRight - width, y, width, 20);
    }
    y += kLineSpacing + 2;
    for (const std::string &line : WrapText(page.text, kRightPaneWidth, kPageScale)) {
        if (y > kDetailBottom - kPageLineSpacing) {
            break;
        }
        AddGameLabel(*m_detail, line, kRightPaneX, static_cast<float>(y), kPageScale, page.color);
        y += kPageLineSpacing;
    }
}

void Catalogue::Draw() {
    SyncRows(true);
    m_banner->title = m_source.title;
    m_list_heading->SetText(m_source.list_heading);
    m_summary->visible = m_source.summary && !m_source.summary_label.empty();
    if (m_summary->visible) {
        const TrackerTally tally = m_source.summary();
        m_summary_label->SetText(m_source.summary_label);
        m_tally->Set(tally.done, tally.total);
    }
    BuildDetail();
    m_controls->SetText(m_source.controls);

    m_root.Layout();
    node::RenderCanvas canvas;
    m_root.Draw(canvas);
}

} // namespace dc::ui
