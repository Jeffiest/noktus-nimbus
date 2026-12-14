#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

#include "options/rows.hpp"
#include "platform/config.hpp"
#include "ui/framework.hpp"
#include "ui/node/retail.hpp"
#include "ui/node/root.hpp"
#include "ui/node/widgets.hpp"

namespace dc::game {
class CTexture;
} // namespace dc::game

namespace dc::options {

constexpr int kTabY = 96;
constexpr int kTabGap = 24;
constexpr int kTabsRight = 532;
constexpr int kTabArrow = 14;
constexpr int kRowY = 138;
constexpr int kRowStep = 25;
constexpr int kVisibleRows = 8;
constexpr int kLabelX = 138;
constexpr int kValueX = 374;
constexpr int kValueRight = 554;
constexpr int kBarX = 580;
constexpr int kExitX = 136;
constexpr int kExitY = 352;
constexpr int kExitWidth = 60;
constexpr int kExitHeight = 32;
constexpr int kHelpY = kExitY + 44;

/**
 * Row index meaning the cursor is on the page tabs rather than on a row.
 */
constexpr int kOnTabs = -1;

// Calibrating HDR: a field at the most HDR10 holds, with a square in its middle at the peak being tried. Both are in the frame's 2D space.
constexpr int kStepLabelY = 140;
constexpr int kPatchX = 266;
constexpr int kPatchY = 166;
constexpr int kPatchWidth = 160;
constexpr int kPatchHeight = 112;
constexpr int kSquare = 40;
constexpr int kCalibrateValueY = 292;
constexpr int kCalibrateCenter = kPatchX + kPatchWidth / 2;
constexpr int kBackY = kHelpY + 20;

/**
 * Which step of calibrating HDR the screen is on.
 */
enum class Calibration {
    Off,
    Peak,
    PaperWhite,
};

/**
 * Clickable glyph the mouse pointer is over, drawn highlighted.
 */
enum class Glyph {
    None,
    L1,
    R1,
    Up,
    Down,
};

/**
 * State of the open options screen: its step, cursor, page, scroll and input tracking.
 */
struct Screen {
    bool                open = false;
    int                 mode = 0;
    int                 block_no = 0;
    int                 step = 0;
    int                 step_count = 0;
    bool                texture_ready = false;
    game::CTexture     *texture = nullptr;
    int                 page = 0;
    int                 row = 0;
    int                 first_tab = 0;
    int                 last_tab_dir = 1; /**< -1 after moving to a tab on the left, +1 to the right. */
    int                 last_row_dir = 1; /**< -1 after stepping a value left, +1 right. */
    std::vector<int>    first_row;
    float               cursor_x = 0.0f;
    float               cursor_y = 0.0f;
    int                 bar_frames = 0;
    platform::Config    opened;
    bool                save_failed = false;
    std::string         display_now;
    short              *game_messages = nullptr;
    std::array<int, 16> held = {}; /**< Frames each pad button bit has been held. */
    bool                pointing = false;
    float               pointer_x = 0.0f;
    float               pointer_y = 0.0f;
    std::uint32_t       mouse_buttons = 0;
    Glyph               glyph = Glyph::None;
    int                 binding_row = -1;
    std::string         binding_prompt;
    std::string         binding_wait;
    Calibration         calibration = Calibration::Off;
    platform::Config    before_calibration; /**< Put back if calibrating is backed out of. */
    int                 patches_in = 0;     /**< Ticks until the peak step's patches show. */
    std::array<double, 3> opening_ms = {};  /**< The game thread's time opening: Open, its textures, the first drawing. Logged when it's more than a frame's worth. */
    bool                drawn_once = false;
};

extern Screen g_screen;

/**
 * Localised labels and help messages the screen draws, built for the current language.
 */
/**
 * One of the screen's lines of text: a label in the screen's control tree (Texts::root), which a draw this frame places and shows
 * (docs/UI_FRAMEWORK.md, section 18). It keeps its text, colour and alignment, as the framework's Label it stands in for did.
 */
class Text {
public:
    /** Makes its label, last under `parent` (drawn over what's before it). */
    void Attach(ui::node::Control &parent);

    void SetText(std::string_view text);
    void SetColor(u32 color);
    void SetAlignment(ui::Alignment align);
    const std::string &GetText() const;

    /** Its width in whole logical pixels, as the framework's Label measured it. */
    int GetWidth() const;

    /** Shows it this frame standing on (x, y) by its alignment, at the game's alpha (0x80 opaque). */
    void Draw(int x, int y, int alpha);

    /** Hides it until it's drawn again. */
    void Hide();

private:
    ui::node::Label *m_label = nullptr;
    ui::Alignment    m_align = ui::Alignment::Left;
};

/** The hand, the brackets and the rows' scroll bar the screen keeps across its draws (options/draw.cpp). */
ui::Cursor    &SelectionCursor();
ui::Brackets  &SelectionBrackets();
ui::ScrollBar &RowsScrollBar();

struct Texts {
    /**
     * The screen as a control tree, in the order it's drawn: the title's plate, the tabs' plate, the rows' scroll bar, EXIT, the help
     * window (retail's message, drawn by its draw signal), the texts, then the brackets and the hand. Each frame every piece is hidden,
     * those drawn shown, and the tree drawn once (DrawShown).
     */
    ui::node::Root root;

    ui::node::TextureRect     *title_plate = nullptr;
    ui::node::RetailTabPlate  *tab_plate = nullptr;
    ui::node::RetailScrollBar *scroll_bar = nullptr;
    ui::node::TextureRect     *exit_plate = nullptr;
    ui::node::Control         *help_window = nullptr;
    ui::node::RetailBrackets  *brackets = nullptr;
    ui::node::MenuHand        *hand = nullptr;

    std::deque<Text>             tabs;
    std::deque<std::deque<Text>> labels;
    std::deque<std::deque<Text>> values;
    Text                         left;  /**< The tabs' arrows. */
    Text                         right;
    Text                         row_left; /**< A chosen row's value's arrows (and the calibration value's). */
    Text                         row_right;
    Text                         l1;
    Text                         r1;
    Text                         shortcuts;
    Text                         calibrate_title;
    Text                         calibrate_value;
    Text                         peak;
    Text                         paper_white;
    Text                         next;
    Text                         done;
    Text                         back;
    text::GameTextFile           help;

    Texts();

    /** Hides every text, before a frame's draws show those it draws. */
    void HideAll();

    /** Draws the texts shown this frame. */
    void DrawShown();
};

/**
 * Returns the screen's texts, building them on first use after a language change.
 */
Texts &GetTexts();

/**
 * Returns whether the calibration step's value can move this way (-1 or 1).
 */
bool CalibrationCanStep(int direction);

/**
 * Returns the row a config.json name belongs to, or nullptr.
 */
const Row *FindRow(std::string_view key);

/**
 * Returns the page the screen shows.
 */
const Page &CurrentPage();

/**
 * Returns the number of setting rows on a page.
 */
int RowCount(int page);

/**
 * Returns the first visible row of the current page.
 */
int FirstRow();

/**
 * Returns the screen y of a row of the current page.
 */
int RowTop(int row);

/**
 * Returns whether a page has more rows than fit and so shows a scroll bar.
 */
bool Scrolls(int page);

/**
 * Returns the screen x of a page tab, counting from the first visible tab.
 */
int TabX(int tab);

/**
 * Returns the last page tab that fits on screen.
 */
int LastVisibleTab();

/**
 * Returns the screen x of the L1 glyph left of the tabs.
 */
int L1X();

/**
 * Returns the screen x of the R1 glyph right of the tabs.
 */
int R1X();

/**
 * Opens the screen, loading its files into buffer (the read buffer when null). Returns 0 on failure.
 */
int Open(int mode, int block_no, u_long128 *buffer);

/**
 * Runs one frame of the screen. Returns 1 once it has faded out and closed.
 */
int Run();

/**
 * Draws the screen.
 */
void Draw();

} // namespace dc::options
