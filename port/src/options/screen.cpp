#include "options/screen.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <memory>
#include <optional>

#include "app/gameloop.hpp"
#include "battlemenu/strings.hpp"
#include "clsmes.hpp"
#include "dataread.hpp"
#include "dialog/framework.hpp"
#include "gamepad.hpp"
#include "gameutil.hpp"
#include "render/types.hpp"
#include "fishing/host.hpp"
#include "item/host.hpp"
#include "localize/localize.hpp"
#include "mainselect.hpp"
#include "memcard.hpp"
#include "menu_draw.hpp"
#include "menu_dungeon.hpp"
#include "menu_manual.hpp"
#include "menuetc.hpp"
#include "options/quality_pick.hpp"
#include "platform/display.hpp"
#include "platform/input.hpp"
#include "platform/window.hpp"
#include "quest/quests.hpp"
#include "render/renderer_calls.hpp"
#include "snd.hpp"
#include "sound.hpp"
#include "texture.hpp"
#include "title/title_menu.hpp"
#include "ui/area_card.hpp"
#include "ui/framework.hpp"
#include "ui/georama_requests.hpp"
#include "ui/node/render_canvas.hpp"
#include "ui/node/retail.hpp"
#include "ui/node/scene_document.hpp"

namespace dc::options {

using namespace dc::game;
using namespace dc::battlemenu;
using namespace dc::localize;
using namespace dc::platform;
using namespace dc::quest;

Screen g_screen;

namespace {

constexpr int kRepeatDelay = 30;
constexpr int kRepeatStep = 5;
constexpr int kBarFrames = 75;

constexpr int kPeakHelp = 993;
constexpr int kPaperWhiteHelp = 994;
constexpr int kDisplayNowHelp = 995;
constexpr int kDisplayHelp = 996;
constexpr int kSaveHelp = 997;
constexpr int kExitHelp = 999;
constexpr int kPageHelp = 900;
constexpr int kRowHelp = 1000;

constexpr const char *kGlyphL1 = "{L1}";
constexpr const char *kGlyphR1 = "{R1}";

constexpr const char *kShortcutsText = "{square} Reset page\n{triangle} Undo changes\n{circle} Close";
constexpr const char *kSaveHelpText = "Could not save.\nChanges apply now.\nClose to retry writing\nconfig.json.";
constexpr const char *kDisplayHelpText = "The display could not\nchange, and kept the\nmode it had. Try\nanother mode or size.";
constexpr const char *kTurnPageText = "{L1} {R1} turn the page.";
constexpr const char *kExitHelpText =
    "{cross} Close\n{square} This page's defaults\n{triangle} Undo every change\n{circle} Close from any row";
constexpr const char *kDisplayNowText = "The display could not\nchange as asked. It is\nnow %1";
constexpr const char *kFullscreenNowText = "fullscreen.";
constexpr const char *kPeakHelpText = "Raise it until the\nmiddle square fades.\nIf it never does, turn\nTV tone mapping off.";
constexpr const char *kPaperWhiteHelpText = "How bright the game's\nwhite is. Choose what\nlooks comfortable in\nyour room.";
constexpr const char *kNextText = "{cross} Next";
constexpr const char *kDoneText = "{cross} Done";
constexpr const char *kBackText = "{circle} Back";

// The peak is tried in steps a display's limit can be found to: 10 nits up to 1,000, then 50, then 100. A display brighter than the last isn't known of.
constexpr int kLeastPeak = 100;
constexpr int kMostPeak = 4000;
constexpr int kLeastPaperWhite = 80;
constexpr int kMostPaperWhite = 500;
constexpr int kPaperWhiteStep = 10;
// HDR10's most, which no display reaches, so the field is always as bright as the display goes.
constexpr float kBrightestField = 10000.0f;
// Patches show from the next frame, but the step's own 2D only once its tick is played, which can be a tick or two later.
// Shown at once, the field would flash over the Display page's rows.
constexpr int kPatchesWait = 3;
constexpr const char *kWindowNowText = "a %1 x %2\nwindow.";

int HelpIndex(int page, int row) {
    int index = row;
    for (int p = 0; p < page; ++p) {
        index += RowCount(p);
    }
    return index;
}

const Row *CurrentRow() {
    return g_screen.row >= 0 && g_screen.row < RowCount(g_screen.page) ? &CurrentPage().rows[g_screen.row] : nullptr;
}

void ShowBar() {
    if (Scrolls(g_screen.page)) {
        g_screen.bar_frames = kBarFrames;
    }
}

void ScrollTo(int first) {
    int most = std::max(0, RowCount(g_screen.page) - kVisibleRows);
    first = std::clamp(first, 0, most);
    if (first != FirstRow()) {
        g_screen.first_row[g_screen.page] = first;
        ShowBar();
    }
}

void CursorToScroll() {
    if (CurrentRow() != nullptr) {
        g_screen.row = std::clamp(g_screen.row, FirstRow(), FirstRow() + kVisibleRows - 1);
    }
}

void ScrollToCursor() {
    if (CurrentRow() == nullptr) {
        return;
    }
    if (g_screen.row < FirstRow()) {
        ScrollTo(g_screen.row);
    } else if (g_screen.row >= FirstRow() + kVisibleRows) {
        ScrollTo(g_screen.row - kVisibleRows + 1);
    }
}

void ShowPageTab() {
    g_screen.first_tab = std::min(g_screen.first_tab, g_screen.page);
    while (g_screen.page > LastVisibleTab()) {
        ++g_screen.first_tab;
    }
}

void Apply(const Config &config) {
    Config changed = config;
    QualitySettleByHand(ConfigGet(), changed);
    // Written once, as the screen closes: a step at a time, writing the file each step could cost a hitch each.
    g_screen.save_failed = !DisplayApply([&] { return ConfigChange(changed, Saving::Later); });
    ListResolutions();
}

void FollowWindow() {
    if (std::optional<bool> saved = DisplayTakePumpSave()) {
        g_screen.save_failed = !*saved;
        ListResolutions();
    }
}

void Step(const Row &row, int direction, bool wrap) {
    Config config = ConfigGet();
    g_screen.last_row_dir = (direction < 0) ? -1 : 1;
    if (StepRow(row, config, direction, wrap)) {
        Apply(config);
        ComMenuSePlay(MENU_SOUND_CURSOR);
    }
}

int PeakStep(int nits, int direction) {
    const int from = direction > 0 ? nits : nits - 1; // a step down from 1,000 is a step of the range below it
    return from >= 2000 ? 100 : from >= 1000 ? 50 : 10;
}

int OnPeakSteps(float nits) {
    const int rounded = static_cast<int>(std::lround(nits));
    const int step = PeakStep(rounded, 1);
    return std::clamp((rounded + step / 2) / step * step, kLeastPeak, kMostPeak);
}

int OnPaperWhiteSteps(float nits, int peak) {
    const int rounded = (static_cast<int>(std::lround(nits)) + kPaperWhiteStep / 2) / kPaperWhiteStep * kPaperWhiteStep;
    return std::clamp(rounded, kLeastPaperWhite, std::max(kLeastPaperWhite, std::min(kMostPaperWhite, peak)));
}

// Only the peak's step has patches. They're taken away as soon as it's left, since they'd show over anything.
void ShowPatches() {
    if (g_screen.calibration != Calibration::Peak || g_screen.patches_in > 0) {
        render::ShowHdrPatches({});
        return;
    }
    const float                  peak = render::HdrShown().peak;
    const render::NoktusHdrPatch patches[] = {
        {.x = kPatchX, .y = kPatchY, .width = kPatchWidth, .height = kPatchHeight, .nits = kBrightestField},
        {.x = kPatchX + (kPatchWidth - kSquare) / 2.0f, .y = kPatchY + (kPatchHeight - kSquare) / 2.0f, .width = kSquare, .height = kSquare, .nits = peak},
    };
    render::ShowHdrPatches(patches);
}

// On coming to the peak step.
void ShowPatchesSoon() {
    g_screen.patches_in = kPatchesWait;
    ShowPatches();
}

void CountDownPatches() {
    if (g_screen.patches_in > 0 && --g_screen.patches_in == 0) {
        ShowPatches();
    }
}

void EndCalibration() {
    g_screen.calibration = Calibration::Off;
    g_screen.patches_in = 0;
    ShowPatches();
}

void CalibrateStep(int direction) {
    Config    config = ConfigGet();
    const int before = g_screen.calibration == Calibration::Peak ? config.hdr_peak : config.hdr_paper_white;
    if (g_screen.calibration == Calibration::Peak) {
        config.hdr_peak = std::clamp(config.hdr_peak + direction * PeakStep(config.hdr_peak, direction), kLeastPeak, kMostPeak);
    } else {
        config.hdr_paper_white = OnPaperWhiteSteps(static_cast<float>(config.hdr_paper_white + direction * kPaperWhiteStep), config.hdr_peak);
    }
    g_screen.last_row_dir = direction;
    if ((g_screen.calibration == Calibration::Peak ? config.hdr_peak : config.hdr_paper_white) == before) {
        return;
    }
    Apply(config);
    ShowPatches();
    ComMenuSePlay(MENU_SOUND_CURSOR);
}

void CalibrateNext() {
    if (g_screen.calibration == Calibration::Peak) {
        Config config = ConfigGet();
        config.hdr_paper_white = OnPaperWhiteSteps(static_cast<float>(config.hdr_paper_white), config.hdr_peak);
        Apply(config);
        g_screen.calibration = Calibration::PaperWhite;
        ShowPatches();
    } else {
        EndCalibration();
    }
    ComMenuSePlay(MENU_SOUND_CONFIRM);
}

void CalibrateBack() {
    if (g_screen.calibration == Calibration::PaperWhite) {
        g_screen.calibration = Calibration::Peak;
        ShowPatchesSoon();
    } else {
        Config config = ConfigGet();
        config.hdr_peak = g_screen.before_calibration.hdr_peak;
        config.hdr_paper_white = g_screen.before_calibration.hdr_paper_white;
        Apply(config);
        EndCalibration();
    }
    ComMenuSePlay(MENU_SOUND_REFUSE);
}

void ShowHelp() {
    ClsMes &mes = CommonMenuMes2;
    short  *buffer = GetTexts().help.Data();
    int     message = kExitHelp;
    if (g_screen.calibration != Calibration::Off) {
        message = g_screen.calibration == Calibration::Peak ? kPeakHelp : kPaperWhiteHelp;
    } else if (DisplayGetWarning() == DisplayWarning::Kept) {
        message = kDisplayHelp;
    } else if (DisplayGetWarning() == DisplayWarning::Changed) {
        WindowMode  mode = DisplayShownMode();
        std::string now = mode.fullscreen ? LocalizeText("options.display.fullscreen_now", kFullscreenNowText)
                                          : LocalizeFormat(LocalizeText("options.display.window_now", kWindowNowText),
                                                           {std::to_string(mode.width), std::to_string(mode.height)});
        if (now != g_screen.display_now) {
            g_screen.display_now = now;
            GetTexts().help.Set(kDisplayNowHelp,
                                LocalizeFormat(LocalizeText("options.help.display_now", kDisplayNowText), {now}));
            buffer = GetTexts().help.Data();
            mes.mes_made = -1;
        }
        message = kDisplayNowHelp;
    } else if (g_screen.save_failed) {
        message = kSaveHelp;
    } else if (g_screen.row == kOnTabs) {
        message = kPageHelp + g_screen.page;
    } else if (const Row *row = CurrentRow()) {
        if (row->help != nullptr) {
            message = kRowHelp + HelpIndex(g_screen.page, g_screen.row);
        } else {
            buffer = g_screen.game_messages;
            message = row->game_help;
        }
    }
    if (mes.buff != buffer || mes.mes_made != message) {
        mes.SetBuff(buffer);
        mes.MakeMesWin(message);
    }
}

void Close() {
    if (g_screen.calibration != Calibration::Off) {
        EndCalibration();
    }
    g_screen.binding_row = -1;
    g_screen.binding_wait.clear();
    g_screen.save_failed = !ConfigChange(ConfigGet());
    g_screen.step = OPTION_STEP_FADE_OUT;
    g_screen.step_count = 0;
    InputSetMenuMouse(false);
    ComMenuSePlay(MENU_SOUND_REFUSE);
}

std::uint16_t HeldButtons() {
    const InputPadState &pad = InputGetPad(0);
    std::uint16_t        held = pad.buttons;
    int                  x = AxisCalibration(pad.left_x);
    int                  y = AxisCalibration(pad.left_y);
    if (x > 120) {
        held |= PAD_RIGHT;
    } else if (x < -120) {
        held |= PAD_LEFT;
    }
    if (y > 120) {
        held |= PAD_DOWN;
    } else if (y < -120) {
        held |= PAD_UP;
    }
    return held;
}

int Pressed(std::uint16_t held, int mask, bool repeat) {
    int fired = 0;
    for (int bit = 0; bit < 16; ++bit) {
        int button = 1 << bit;
        if ((mask & button) == 0) {
            continue;
        }
        if ((held & button) == 0) {
            g_screen.held[bit] = 0;
            continue;
        }
        int frames = ++g_screen.held[bit];
        if (frames == 1 || (repeat && frames > kRepeatDelay && (frames - kRepeatDelay) % kRepeatStep == 0)) {
            fired |= button;
        }
    }
    return fired;
}

void RunBindingCapture() {
    const Row *row = CurrentRow();
    if (row == nullptr || row->action == nullptr) {
        g_screen.binding_row = -1;
        g_screen.binding_wait.clear();
        return;
    }
    if (!g_screen.binding_wait.empty()) {
        if (InputBindSourceHeld(g_screen.binding_wait)) {
            g_screen.binding_prompt = InputBindingLabel(row->action);
            return;
        }
        g_screen.binding_wait.clear();
        g_screen.binding_row = -1;
        return;
    }
    if ((Pressed(HeldButtons(), PAD_CIRCLE, false) & PAD_CIRCLE) != 0) {
        g_screen.binding_row = -1;
        ComMenuSePlay(MENU_SOUND_REFUSE);
        return;
    }
    std::string key = InputTakeBindKey(InputActionTakesGamepad(row->action));
    if (key.empty()) {
        return;
    }
    if (key == "Escape") {
        g_screen.binding_row = -1;
        ComMenuSePlay(MENU_SOUND_REFUSE);
        return;
    }
    Config config = ConfigGet();
    SetBinding(config, row->action, key);
    Apply(config);
    g_screen.binding_prompt = InputBindingLabel(row->action);
    g_screen.binding_wait = key;
    ComMenuSePlay(MENU_SOUND_CONFIRM);
}

void BeginBinding(int row) {
    g_screen.binding_row = row;
    g_screen.binding_prompt = "Press a key...";
    g_screen.binding_wait.clear();
    InputBeginBindCapture();
    ComMenuSePlay(MENU_SOUND_CONFIRM);
}

void SetPage(int page) {
    int  count = static_cast<int>(Pages().size());
    bool on_exit = g_screen.row == RowCount(g_screen.page);
    if (page < g_screen.page) {
        g_screen.last_tab_dir = -1;
    } else if (page > g_screen.page) {
        g_screen.last_tab_dir = 1;
    }
    g_screen.page = (page + count) % count;
    ShowPageTab();
    if (g_screen.row != kOnTabs) {
        g_screen.row = on_exit ? RowCount(g_screen.page) : std::min(g_screen.row, RowCount(g_screen.page) - 1);
        ScrollToCursor();
    }
}

bool Inside(float x, float y, int left, int top, int right, int bottom) {
    return x >= left && x < right && y >= top && y < bottom;
}

void RunMouse() {
    InputMenuMouse mouse = InputTakeMenuMouse();
    std::uint32_t clicked = mouse.buttons & ~g_screen.mouse_buttons;
    bool          moved = mouse.dx != 0.0f || mouse.dy != 0.0f;
    g_screen.mouse_buttons = mouse.buttons;

    if (g_screen.binding_row >= 0) {
        return;
    }
    if ((clicked & 2) != 0) {
        if (g_screen.calibration != Calibration::Off) {
            CalibrateBack();
        } else {
            Close();
        }
        return;
    }
    if (moved || clicked != 0) {
        if (!g_screen.pointing) {
            g_screen.pointing = true;
            g_screen.pointer_x = g_screen.cursor_x + 26.0f;
            g_screen.pointer_y = g_screen.cursor_y + 14.0f;
        }
        int   width = 0;
        int   height = 0;
        float scale = WindowSize(width, height) ? 1.0f / std::min(width / 640.0f, height / 480.0f) : 1.0f;
        g_screen.pointer_x = std::clamp(g_screen.pointer_x + mouse.dx * scale, 0.0f, 639.0f);
        g_screen.pointer_y = std::clamp(g_screen.pointer_y + mouse.dy * scale, 0.0f, 479.0f);
    }
    if (!g_screen.pointing) {
        return;
    }
    if (moved) {
        ShowBar();
    }

    float x = g_screen.pointer_x;
    float y = g_screen.pointer_y;
    if (g_screen.calibration != Calibration::Off) {
        if ((clicked & 1) == 0) {
            return;
        }
        Texts &texts = GetTexts();
        Text &next = g_screen.calibration == Calibration::Peak ? texts.next : texts.done;
        if (Inside(x, y, kExitX - 4, kHelpY - 2, kExitX + next.GetWidth() + 4, kHelpY + 18)) {
            CalibrateNext();
        } else if (Inside(x, y, kExitX - 4, kBackY - 2, kExitX + texts.back.GetWidth() + 4, kBackY + 18)) {
            CalibrateBack();
        } else if (Inside(x, y, kLabelX - 8, kCalibrateValueY - 4, kValueRight + 8, kCalibrateValueY + 20)) {
            CalibrateStep(x < kCalibrateCenter ? -1 : 1);
        }
        return;
    }
    int   rows = RowCount(g_screen.page);
    int   old_row = g_screen.row;
    int   old_page = g_screen.page;

    if (mouse.wheel != 0.0f && Inside(x, y, kLabelX - 8, kRowY, kBarX + 16, kRowY + kVisibleRows * kRowStep)) {
        ScrollTo(FirstRow() + (mouse.wheel > 0.0f ? -1 : 1));
        CursorToScroll();
        moved = true;
    }

    int over_row = -2;
    int over_tab = -1;
    for (int r = FirstRow(); r < std::min(rows, FirstRow() + kVisibleRows); ++r) {
        if (Inside(x, y, kLabelX - 8, RowTop(r) - 1, kValueRight + 8, RowTop(r) + kRowStep - 1)) {
            over_row = r;
        }
    }
    if (Inside(x, y, kExitX, kExitY, kExitX + kExitWidth, kExitY + kExitHeight)) {
        over_row = rows;
    }
    for (int t = g_screen.first_tab; t <= LastVisibleTab(); ++t) {
        if (Inside(x, y, TabX(t) - 8, kTabY - 6, TabX(t) + GetTexts().tabs[t].GetWidth() + 8, kTabY + 22)) {
            over_tab = t;
        }
    }
    int   bar_bottom = kRowY + kVisibleRows * kRowStep;
    Glyph glyph = Glyph::None;
    if (over_tab < 0 && Inside(x, y, L1X() - 4, kTabY - 6, kLabelX + kTabArrow, kTabY + 22)) {
        glyph = Glyph::L1;
    } else if (over_tab < 0 && Inside(x, y, kTabsRight - kTabArrow, kTabY - 6, R1X() + GetTexts().r1.GetWidth() + 4,
                                      kTabY + 22)) {
        glyph = Glyph::R1;
    } else if (Scrolls(g_screen.page) && Inside(x, y, kBarX - 6, kRowY - 4, kBarX + 14, kRowY + 14)) {
        glyph = Glyph::Up;
    } else if (Scrolls(g_screen.page) && Inside(x, y, kBarX - 6, bar_bottom - 18, kBarX + 14, bar_bottom)) {
        glyph = Glyph::Down;
    }
    g_screen.glyph = glyph;
    if (glyph == Glyph::Up || glyph == Glyph::Down) {
        ShowBar();
    }

    if (moved) {
        if (over_row != -2) {
            g_screen.row = over_row;
        } else if (over_tab >= 0 || glyph == Glyph::L1 || glyph == Glyph::R1) {
            g_screen.row = kOnTabs;
        }
    }

    if ((clicked & 1) != 0) {
        if (over_tab >= 0) {
            SetPage(over_tab);
        } else if (glyph == Glyph::L1 || glyph == Glyph::R1) {
            SetPage(g_screen.page + (glyph == Glyph::L1 ? -1 : 1));
        } else if (glyph == Glyph::Up || glyph == Glyph::Down) {
            ScrollTo(FirstRow() + (glyph == Glyph::Up ? -1 : 1));
            CursorToScroll();
        } else if (over_row == rows) {
            Close();
            return;
        } else if (over_row >= 0) {
            const Row &row = CurrentPage().rows[over_row];
            if (row.activate != nullptr) {
                if (x < kValueX) {
                    row.activate();
                }
            } else if (row.action != nullptr) {
                BeginBinding(over_row);
            } else if (x >= kValueX - 8) {
                int value_center = (kValueX + kValueRight) / 2;
                Step(row, x < value_center ? -1 : 1, false);
            }
        }
    }

    if (g_screen.page != old_page || g_screen.row != old_row) {
        ShowBar();
        ComMenuSePlay(MENU_SOUND_CURSOR);
    }
}

void RunCalibration() {
    const std::uint16_t held = HeldButtons();
    const int           moves = Pressed(held, PAD_LEFT | PAD_RIGHT, true);
    const int           actions = Pressed(held, PAD_CROSS | PAD_CIRCLE, false);
    // The rest are only counted, so that one held across calibrating neither fires on the way out nor loses its next press.
    Pressed(held, 0xFFFF & ~(PAD_LEFT | PAD_RIGHT | PAD_CROSS | PAD_CIRCLE), false);
    if (moves != 0 || actions != 0) {
        g_screen.pointing = false;
    }
    if ((actions & PAD_CIRCLE) != 0) {
        CalibrateBack();
    } else if ((actions & PAD_CROSS) != 0) {
        CalibrateNext();
    } else if ((moves & PAD_LEFT) != 0) {
        CalibrateStep(-1);
    } else if ((moves & PAD_RIGHT) != 0) {
        CalibrateStep(1);
    }
}

void RunKeys() {
    if (g_screen.binding_row >= 0) {
        RunBindingCapture();
        return;
    }
    if (g_screen.calibration != Calibration::Off) {
        RunCalibration();
        return;
    }
    int           old_page = g_screen.page;
    int           old_row = g_screen.row;
    std::uint16_t held = HeldButtons();
    int           moves = Pressed(held, PAD_DPAD, true);
    int           pages = Pressed(held, PAD_L1 | PAD_L2 | PAD_R1 | PAD_R2, false);
    int           actions = Pressed(held, PAD_CROSS | PAD_CIRCLE | PAD_SQUARE | PAD_TRIANGLE, false);

    if (moves != 0 || pages != 0 || actions != 0) {
        g_screen.pointing = false;
    }
    if ((pages & (PAD_L1 | PAD_L2)) != 0) {
        SetPage(g_screen.page - 1);
    } else if ((pages & (PAD_R1 | PAD_R2)) != 0) {
        SetPage(g_screen.page + 1);
    }
    int rows = RowCount(g_screen.page);

    if ((moves & PAD_DOWN) != 0) {
        g_screen.row = g_screen.row == rows ? kOnTabs : g_screen.row + 1;
    } else if ((moves & PAD_UP) != 0) {
        g_screen.row = g_screen.row == kOnTabs ? rows : g_screen.row - 1;
    }
    ScrollToCursor();

    int direction = 0;
    if ((moves & PAD_LEFT) != 0) {
        direction = -1;
    } else if ((moves & PAD_RIGHT) != 0) {
        direction = 1;
    }

    if ((actions & PAD_CIRCLE) != 0) {
        Close();
    } else if ((actions & PAD_SQUARE) != 0) {
        Config config = ConfigGet();
        ResetPage(CurrentPage(), config);
        Apply(config);
        ComMenuSePlay(MENU_SOUND_CONFIRM);
    } else if ((actions & PAD_TRIANGLE) != 0) {
        Apply(g_screen.opened);
        ComMenuSePlay(MENU_SOUND_CONFIRM);
    } else if (g_screen.row == kOnTabs) {
        if (direction != 0) {
            SetPage(g_screen.page + direction);
        }
    } else if (const Row *row = CurrentRow()) {
        if (direction != 0) {
            Step(*row, direction, false);
        } else if ((actions & PAD_CROSS) != 0) {
            if (row->activate != nullptr) {
                row->activate();
            } else if (row->action != nullptr) {
                BeginBinding(g_screen.row);
            } else {
                Step(*row, 1, true);
            }
        }
    } else if ((actions & PAD_CROSS) != 0) {
        Close();
    }

    if (g_screen.page != old_page || g_screen.row != old_row) {
        ShowBar();
        ComMenuSePlay(MENU_SOUND_CURSOR);
    }
}

} // namespace

void BeginHdrCalibration() {
    const render::HdrOutput shown = render::HdrShown();
    if (shown.mode == render::NoktusHdr::Off) {
        ComMenuSePlay(MENU_SOUND_REFUSE);
        return;
    }
    g_screen.before_calibration = ConfigGet();
    // From what's shown now, which may be the system's, so that the first step changes nothing.
    Config config = ConfigGet();
    config.hdr_peak = OnPeakSteps(shown.peak);
    config.hdr_paper_white = OnPaperWhiteSteps(shown.paper_white, config.hdr_peak);
    Apply(config);
    g_screen.calibration = Calibration::Peak;
    ShowPatchesSoon();
    ComMenuSePlay(MENU_SOUND_CONFIRM);
}

bool CalibrationCanStep(int direction) {
    const Config &config = ConfigGet();
    if (g_screen.calibration == Calibration::Peak) {
        return direction < 0 ? config.hdr_peak > kLeastPeak : config.hdr_peak < kMostPeak;
    }
    return direction < 0 ? config.hdr_paper_white > kLeastPaperWhite : config.hdr_paper_white < std::min(kMostPaperWhite, config.hdr_peak);
}

void Text::Attach(ui::node::Control &parent) {
    m_label = &parent.Add<ui::node::Label>();
    m_label->visible = false;
    SetColor(ui::ColorWhite);
}

void Text::SetText(std::string_view text) { m_label->SetText(std::string(text)); }

void Text::SetColor(u32 color) {
    ui::node::Lettering lettering;
    lettering.color = ui::node::GameTextColor(color);
    m_label->label_settings = lettering;
}

void Text::SetAlignment(ui::Alignment align) { m_align = align; }

const std::string &Text::GetText() const { return m_label->Text(); }

int Text::GetWidth() const { return static_cast<int>(m_label->CombinedMinimumSize().x); }

void Text::Draw(int x, int y, int alpha) {
    m_label->visible = alpha > 0;
    m_label->SetPlace({static_cast<float>(x), static_cast<float>(y)}, {});
    m_label->horizontal_alignment = m_align == ui::Alignment::Left     ? ui::node::HAlign::Left
                                    : m_align == ui::Alignment::Center ? ui::node::HAlign::Center
                                                                       : ui::node::HAlign::Right;
    m_label->grow_horizontal = m_align == ui::Alignment::Left     ? ui::node::GrowDirection::End
                               : m_align == ui::Alignment::Center ? ui::node::GrowDirection::Both
                                                                  : ui::node::GrowDirection::Begin;
    m_label->modulate.a = static_cast<float>(alpha) / 128.0f;
}

void Text::Hide() { m_label->visible = false; }

void Texts::HideAll() {
    ui::node::Control &content = root.Content();
    for (std::size_t i = 0; i < content.ChildCount(); i++) {
        content.Child(i).visible = false;
    }
}

void Texts::DrawShown() {
    root.Layout();
    ui::node::RenderCanvas canvas;
    root.Draw(canvas);
}

Texts::Texts() {
    ui::node::Control &content = root.Content();
    content.theme = ui::node::PortScreenTheme();
    // Retail's pictures here are sampled by their texels (the screen draws with the bilinear switch off).
    content.texture_filter = ui::node::TextureFilter::Nearest;
    title_plate = &content.Add<ui::node::TextureRect>();
    title_plate->expand = true;
    tab_plate = &content.Add<ui::node::RetailTabPlate>();
    scroll_bar = &content.Add<ui::node::RetailScrollBar>(RowsScrollBar());
    exit_plate = &content.Add<ui::node::TextureRect>();
    exit_plate->expand = true;
    help_window = &content.Add<ui::node::Control>();
    help_window->mouse_filter = ui::node::MouseFilter::Ignore;
    for (Text *text : {&left, &right, &row_left, &row_right, &l1, &r1, &shortcuts, &calibrate_title, &calibrate_value, &peak, &paper_white,
                       &next, &done, &back}) {
        text->Attach(root.Content());
    }
    left.SetText("<");
    right.SetText(">");
    row_left.SetText("<");
    row_right.SetText(">");
    l1.SetText(kGlyphL1);
    r1.SetText(kGlyphR1);

    shortcuts.SetText(LocalizeText("options.shortcuts", kShortcutsText));
    const auto set = [](Text &label, std::string_view text, u32 color, ui::Alignment align) {
        label.SetText(text);
        label.SetColor(color);
        label.SetAlignment(align);
    };
    set(calibrate_title, LocalizeText("options.video.hdr_calibrate.label", "Calibrate HDR"), ui::ColorGold, ui::Alignment::Center);
    set(calibrate_value, {}, ui::ColorYellow, ui::Alignment::Center);
    set(peak, LocalizeText("options.video.hdr_peak.label", "Peak Brightness"), ui::ColorWhite, ui::Alignment::Center);
    set(paper_white, LocalizeText("options.video.hdr_paper_white.label", "Paper White"), ui::ColorWhite, ui::Alignment::Center);
    set(next, LocalizeText("options.calibrate.next", kNextText), ui::ColorWhite, ui::Alignment::Left);
    set(done, LocalizeText("options.calibrate.done", kDoneText), ui::ColorWhite, ui::Alignment::Left);
    set(back, LocalizeText("options.calibrate.back", kBackText), ui::ColorWhite, ui::Alignment::Left);

    help.Set(kSaveHelp, LocalizeText("options.help.save_failed", kSaveHelpText));
    help.Set(kDisplayHelp, LocalizeText("options.help.display_kept", kDisplayHelpText));
    help.Set(kExitHelp, LocalizeText("options.help.exit", kExitHelpText));
    help.Set(kPeakHelp, LocalizeText("options.calibrate.peak.help", kPeakHelpText));
    help.Set(kPaperWhiteHelp, LocalizeText("options.calibrate.paper_white.help", kPaperWhiteHelpText));

    int index = 0;
    int page_index = 0;
    for (const Page &page : Pages()) {
        tabs.emplace_back().Attach(root.Content());
        tabs.back().SetText(LocalizeText(PageKey(page.name), page.name));
        help.Set(kPageHelp + page_index++, LocalizeText(PageKey(page.name) + ".help", page.help) + "\n" +
                                               LocalizeText("options.help.turn_page", kTurnPageText));
        labels.emplace_back();
        values.emplace_back();
        for (const Row &row : page.rows) {
            labels.back().emplace_back().Attach(root.Content());
            labels.back().back().SetText(LocalizeText("options." + std::string(row.key) + ".label", row.label));
            values.back().emplace_back().Attach(root.Content());
            values.back().back().SetAlignment(ui::Alignment::Center);
            if (row.help != nullptr) {
                help.Set(kRowHelp + index, LocalizeText("options." + std::string(row.key) + ".help", row.help));
            }
            ++index;
        }
    }
    brackets = &content.Add<ui::node::RetailBrackets>(&SelectionBrackets());
    hand = &content.Add<ui::node::MenuHand>(&SelectionCursor());
    hand->takes_pointer = true;
}

namespace {

std::unique_ptr<Texts> g_texts;
int                    g_texts_language = -1;

void RefreshTextsForLanguage() {
    if (g_texts && g_texts_language != LanguageCode) {
        g_texts.reset();
    }
}

} // namespace

Texts &GetTexts() {
    if (!g_texts) {
        g_texts = std::make_unique<Texts>();
        g_texts_language = LanguageCode;
    }
    return *g_texts;
}

const Row *FindRow(std::string_view key) {
    for (const Page &page : Pages()) {
        for (const Row &row : page.rows) {
            if (row.key != nullptr && key == row.key) {
                return &row;
            }
        }
    }
    return nullptr;
}

const Page &CurrentPage() {
    return Pages()[g_screen.page];
}

int RowCount(int page) {
    return static_cast<int>(Pages()[page].rows.size());
}

int FirstRow() {
    return g_screen.first_row[g_screen.page];
}

int RowTop(int row) {
    return kRowY + (row - FirstRow()) * kRowStep;
}

bool Scrolls(int page) {
    return RowCount(page) > kVisibleRows;
}

int TabX(int tab) {
    int x = kLabelX + kTabArrow;
    for (int t = g_screen.first_tab; t < tab; ++t) {
        x += GetTexts().tabs[t].GetWidth() + kTabGap;
    }
    return x;
}

int LastVisibleTab() {
    int last = g_screen.first_tab;
    int count = static_cast<int>(Pages().size());
    while (last + 1 < count && TabX(last + 1) + GetTexts().tabs[last + 1].GetWidth() <= kTabsRight - kTabArrow) {
        ++last;
    }
    return last;
}

int L1X() {
    return kLabelX - GetTexts().l1.GetWidth() - 12;
}

int R1X() {
    return kTabsRight + 12;
}

int Open(int mode, int block_no, u_long128 *buffer) {
    const auto opening = std::chrono::steady_clock::now();
    if (buffer == nullptr) {
        buffer = reinterpret_cast<u_long128 *>(read_buffer);
    }

    u_long128 *data = MenuCalcBufAlignment(buffer);
    StartReadBG();

    if (LoadFileBGMenuData(const_cast<char *>("option.pac"), data) <= 0) {
        return 0;
    }

    RefreshTextsForLanguage();
    g_screen = Screen{};
    g_screen.open = true;
    g_screen.mode = mode;
    g_screen.block_no = block_no;

    if (mode == OPTION_OPEN_TITLE) {
        GamePad.SetAutoRepeat(PAD_DPAD, 30, 5);
        GamePad.MenuModeOn(120);
    }

    GetTexts();
    ListResolutions();
    g_screen.step = OPTION_STEP_FADE_IN;
    g_screen.first_row.assign(Pages().size(), 0);
    g_screen.cursor_x = kLabelX - 48.0f;
    g_screen.cursor_y = RowTop(0);
    g_screen.opened = ConfigGet();
    DisplayTakePumpSave();
    g_screen.opening_ms[0] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - opening).count();
    return 1;
}

int Run() {
    int result = 0;
    FollowWindow();

    switch (g_screen.step) {
        case OPTION_STEP_FADE_IN:
            if (!g_screen.texture_ready) {
                ReadBG();

                if (ReadBGSync() == 0) {
                    const auto loading = std::chrono::steady_clock::now();
                    auto textures = std::make_unique<LOADTEXTURE_INFO2[]>(3);
                    textures[0] = {.name = const_cast<char *>("#frame_image_option#640#" SCREEN_HEIGHT_STR "#4"),
                                   .block_no = g_screen.block_no,
                                   .mipmap = 0};
                    textures[1] = {.name = nullptr, .block_no = g_screen.block_no, .mipmap = 0};
                    textures[2] = {.name = nullptr, .block_no = 0, .mipmap = 0};
                    BG_READ_INFO *file = GetReadBGFile(0);
                    textures[1].name = reinterpret_cast<char *>(GetPackFile(reinterpret_cast<u_int *>(file->buffer), const_cast<char *>("option.img"), nullptr));
                    TexManager.DeleteTextureBlock(g_screen.block_no);
                    TexManager.CleanUpTextureList();
                    TexManager.LoadTextureBlockEX(-1, textures.get());
                    g_screen.texture = TexManager.GetTexture(const_cast<char *>("option2"), -1);

                    if (g_screen.mode == OPTION_OPEN_TITLE) {
                        InitMenuMesSet(MENU_MES_SET_ALLMENU,
                                       reinterpret_cast<short *>(GetPackFile(reinterpret_cast<u_int *>(file->buffer), const_cast<char *>("allmenu.mes"), nullptr)));
                    }

                    g_screen.game_messages = CommonMenuMes2.buff;
                    ShowHelp();
                    g_screen.texture_ready = true;
                    g_screen.opening_ms[1] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - loading).count();
                }
            }

            if (g_screen.texture_ready && g_screen.step_count > 12) {
                g_screen.step = OPTION_STEP_RUN;
                g_screen.step_count = 0;
                Pressed(HeldButtons(), 0xFFFF, false);
                InputSetMenuMouse(true);
                g_screen.mouse_buttons = InputTakeMenuMouse().buttons;
            }

            break;
        case OPTION_STEP_FADE_OUT:
            if (g_screen.step_count > 24) {
                if (g_screen.mode == OPTION_OPEN_TITLE) {
                    GamePad.AutoRepeatOff();
                    GamePad.MenuModeOff();
                    GamePad.SetAutoRepeat(PAD_UP | PAD_DOWN, 30, 9);
                    GamePad.MenuModeOn(120);
                }

                CommonMenuMes2.SetBuff(g_screen.game_messages);
                CommonMenuMes2.mes_made = -1;
                g_screen.open = false;
                result = 1;
            }

            break;
        default:
            if (g_screen.bar_frames > 0) {
                g_screen.bar_frames--;
            }
            CountDownPatches();
            RunMouse();
            if (g_screen.step == OPTION_STEP_RUN) {
                RunKeys();
            }
            ShowHelp();
            break;
    }

    return result;
}

std::vector<std::pair<std::string, std::string>> OptionStrings() {
    std::vector<std::pair<std::string, std::string>> out = {
        {"options.shortcuts",              kShortcutsText    },
        {"options.help.save_failed",       kSaveHelpText     },
        {"options.help.display_kept",      kDisplayHelpText  },
        {"options.help.turn_page",         kTurnPageText     },
        {"options.help.exit",              kExitHelpText     },
        {"options.help.display_now",       kDisplayNowText   },
        {"options.display.fullscreen_now", kFullscreenNowText},
        {"options.display.window_now",     kWindowNowText    },
        {"options.calibrate.peak.help",        kPeakHelpText       },
        {"options.calibrate.paper_white.help", kPaperWhiteHelpText },
        {"options.calibrate.next",             kNextText           },
        {"options.calibrate.done",             kDoneText           },
        {"options.calibrate.back",             kBackText           },
    };
    for (auto &entry : RowStrings()) {
        out.push_back(std::move(entry));
    }
    for (auto &entry : ui::area_card::Strings()) {
        out.push_back(std::move(entry));
    }
    for (auto &entry : BattleMenuStrings()) {
        out.push_back(std::move(entry));
    }
    for (auto &entry : game::FloorSelectStrings()) {
        out.push_back(std::move(entry));
    }
    for (auto &entry : JournalStrings()) {
        out.push_back(std::move(entry));
    }
    ui::georama_requests::AppendStrings(out);
    for (auto &entry : title::menu::Strings()) {
        out.push_back(std::move(entry));
    }
    for (auto &entry : dialog::Strings()) {
        out.push_back(std::move(entry));
    }
    for (auto &entry : QuestStrings()) {
        out.push_back(std::move(entry));
    }
    for (auto &entry : ui::node::UiDocumentStrings()) {
        out.push_back(std::move(entry));
    }
    for (auto &entry : fishing::Strings()) {
        out.push_back(std::move(entry));
    }
    for (auto &entry : item::Strings()) {
        out.push_back(std::move(entry));
    }
    return out;
}

} // namespace dc::options
