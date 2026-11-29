#include "look.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <vector>

namespace noktus::launcher {

extern const unsigned char kSourceSansRegular[];
extern const std::size_t   kSourceSansRegularSize;
extern const unsigned char kSourceSansSemibold[];
extern const std::size_t   kSourceSansSemiboldSize;

namespace {

constexpr float kBodyPixels = 17.0f;
constexpr float kTitlePixels = 46.0f;
constexpr float kCaptionPixels = 15.0f;
constexpr float kHeaderHeight = 104.0f;

ImVec4 Rgb(int rgb, float alpha = 1.0f) {
    return ImVec4(static_cast<float>((rgb >> 16) & 0xFF) / 255.0f, static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
                  static_cast<float>(rgb & 0xFF) / 255.0f, alpha);
}

ImU32 Packed(int rgb, float alpha = 1.0f) {
    return ImGui::ColorConvertFloat4ToU32(Rgb(rgb, alpha));
}

// The night: deep blue-violet, the moon's pale gold, and the gold the main buttons share with it.
constexpr int kNight = 0x0E1324;
constexpr int kNightHigh = 0x1C1744;
constexpr int kNightBlue = 0x0D2B4C;
constexpr int kPanel = 0x161D33;
constexpr int kPanelHover = 0x222C4A;
constexpr int kPanelActive = 0x2C3A62;
constexpr int kText = 0xE6E8EF;
constexpr int kTextDim = 0x8B94AB;
constexpr int kMoon = 0xEFE9D2;
constexpr int kGold = 0xE0A940;
constexpr int kGoldHover = 0xEDBC5A;
constexpr int kGoldActive = 0xC8922E;
constexpr int kGoldText = 0x1B1407;
constexpr int kProblem = 0xF08A7E;

float scale_ = 1.0f;

// Read once and kept for the atlas, which reads the font's bytes whenever it builds.
std::vector<unsigned char> title_bytes;

ImFont *AddFont(const unsigned char *bytes, std::size_t size, float pixels) {
    ImFontConfig config;
    config.FontDataOwnedByAtlas = false; // the bytes are the program's own, or kept above
    config.OversampleH = 2;
    return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(const_cast<unsigned char *>(bytes), static_cast<int>(size), std::round(pixels * scale_),
                                                       &config);
}

} // namespace

Fonts ApplyLook(float scale, const std::filesystem::path &title_font) {
    scale_ = scale;
    Fonts fonts;
    fonts.body = AddFont(kSourceSansRegular, kSourceSansRegularSize, kBodyPixels); // the first added is the default
    fonts.strong = AddFont(kSourceSansSemibold, kSourceSansSemiboldSize, kBodyPixels);
    fonts.caption = AddFont(kSourceSansRegular, kSourceSansRegularSize, kCaptionPixels);
    {
        std::ifstream stream(title_font, std::ios::binary);
        title_bytes.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
        // ImGui stops building every font if one won't read, so a file that isn't a TrueType font (damaged, or something else under that
        // name) is passed over for Source Sans. Its tables' directory has to fit, and say what TrueType's does.
        const auto big = [&](std::size_t at, int bytes) {
            std::uint32_t value = 0;
            for (int i = 0; i < bytes; i++) {
                value = value << 8 | title_bytes[at + static_cast<std::size_t>(i)];
            }
            return value;
        };
        const bool truetype = title_bytes.size() >= 12 && (big(0, 4) == 0x00010000u || big(0, 4) == 0x74727565u /* 'true' */) &&
                              big(4, 2) > 0 && 12 + big(4, 2) * 16 <= title_bytes.size();
        if (!truetype) {
            title_bytes.clear();
        }
    }
    fonts.title = title_bytes.empty() ? AddFont(kSourceSansSemibold, kSourceSansSemiboldSize, kTitlePixels)
                                      : AddFont(title_bytes.data(), title_bytes.size(), kTitlePixels);

    ImGuiStyle &style = ImGui::GetStyle();
    style = ImGuiStyle();
    style.WindowPadding = ImVec2(20.0f, 16.0f);
    style.FramePadding = ImVec2(10.0f, 6.0f);
    style.ItemSpacing = ImVec2(10.0f, 9.0f);
    style.ItemInnerSpacing = ImVec2(8.0f, 6.0f);
    style.WindowRounding = 0.0f;
    style.ChildRounding = 6.0f;
    style.FrameRounding = 6.0f;
    style.GrabRounding = 6.0f;
    style.TabRounding = 6.0f;
    style.PopupRounding = 6.0f;
    style.ScrollbarRounding = 6.0f;
    style.WindowBorderSize = 0.0f;
    style.ChildBorderSize = 1.0f;
    style.FrameBorderSize = 0.0f;
    style.TabBarBorderSize = 1.0f;
    style.SeparatorTextBorderSize = 1.0f;

    ImVec4 *colours = style.Colors;
    colours[ImGuiCol_Text] = Rgb(kText);
    colours[ImGuiCol_TextDisabled] = Rgb(kTextDim);
    colours[ImGuiCol_WindowBg] = Rgb(kNight);
    colours[ImGuiCol_ChildBg] = Rgb(0x111830);
    colours[ImGuiCol_PopupBg] = Rgb(0x141B31);
    colours[ImGuiCol_Border] = Rgb(0x2A3352);
    colours[ImGuiCol_FrameBg] = Rgb(kPanel);
    colours[ImGuiCol_FrameBgHovered] = Rgb(kPanelHover);
    colours[ImGuiCol_FrameBgActive] = Rgb(kPanelActive);
    colours[ImGuiCol_Button] = Rgb(0x232D4B);
    colours[ImGuiCol_ButtonHovered] = Rgb(0x313E68);
    colours[ImGuiCol_ButtonActive] = Rgb(0x3B4B7C);
    colours[ImGuiCol_Header] = Rgb(0x232D4B);
    colours[ImGuiCol_HeaderHovered] = Rgb(0x313E68);
    colours[ImGuiCol_HeaderActive] = Rgb(0x3B4B7C);
    colours[ImGuiCol_Tab] = Rgb(kNight);
    colours[ImGuiCol_TabHovered] = Rgb(0x2A3560);
    colours[ImGuiCol_TabSelected] = Rgb(0x1F2950);
    colours[ImGuiCol_TabSelectedOverline] = Rgb(kGold);
    colours[ImGuiCol_TabDimmed] = Rgb(kNight);
    colours[ImGuiCol_TabDimmedSelected] = Rgb(0x1F2950);
    colours[ImGuiCol_CheckMark] = Rgb(kGold);
    colours[ImGuiCol_SliderGrab] = Rgb(kGold);
    colours[ImGuiCol_SliderGrabActive] = Rgb(kGoldActive);
    colours[ImGuiCol_PlotHistogram] = Rgb(kGold);
    colours[ImGuiCol_PlotHistogramHovered] = Rgb(kGoldHover);
    colours[ImGuiCol_Separator] = Rgb(0x2A3352);
    colours[ImGuiCol_TableHeaderBg] = Rgb(0x1A2340);
    colours[ImGuiCol_TableRowBg] = Rgb(kNight, 0.0f);
    colours[ImGuiCol_TableRowBgAlt] = Rgb(0x151C34);
    colours[ImGuiCol_TableBorderLight] = Rgb(0x222B47);
    colours[ImGuiCol_ScrollbarBg] = Rgb(kNight, 0.0f);
    colours[ImGuiCol_ScrollbarGrab] = Rgb(0x2A3352);
    colours[ImGuiCol_NavCursor] = Rgb(kGold);
    style.ScaleAllSizes(scale);
    return fonts;
}

void DrawHeader(const Fonts &fonts, const char *line) {
    const ImGuiStyle &style = ImGui::GetStyle();
    const float       height = std::round(kHeaderHeight * scale_);
    // Across the whole window, padding and all.
    const ImVec2 window = ImGui::GetWindowPos();
    const ImVec2 top_left = window;
    const ImVec2 bottom_right(window.x + ImGui::GetWindowWidth(), window.y + height);
    ImDrawList  *draw = ImGui::GetWindowDrawList();
    draw->AddRectFilledMultiColor(top_left, bottom_right, Packed(kNightHigh), Packed(kNightBlue), Packed(kNight), Packed(kNight));

    // A few stars, always the same ones, so the sky doesn't shimmer as the window is resized.
    static constexpr std::array<std::array<float, 3>, 14> kStars = {{{0.07f, 0.22f, 1.0f}, {0.15f, 0.62f, 0.6f}, {0.24f, 0.30f, 0.8f},
                                                                    {0.33f, 0.74f, 0.5f}, {0.41f, 0.16f, 0.7f}, {0.52f, 0.55f, 0.5f},
                                                                    {0.58f, 0.24f, 0.9f}, {0.64f, 0.78f, 0.6f}, {0.70f, 0.40f, 0.5f},
                                                                    {0.76f, 0.12f, 0.8f}, {0.80f, 0.66f, 0.5f}, {0.90f, 0.82f, 0.7f},
                                                                    {0.95f, 0.30f, 0.6f}, {0.62f, 0.48f, 0.4f}}};
    const float width = bottom_right.x - top_left.x;
    for (const auto &[x, y, bright] : kStars) {
        draw->AddCircleFilled(ImVec2(top_left.x + x * width, top_left.y + y * height), 1.2f * scale_, Packed(kMoon, 0.35f + 0.45f * bright));
    }
    // The moon: a pale disc with a soft glow, the night taking a bite from it.
    const ImVec2 moon(bottom_right.x - 62.0f * scale_, top_left.y + height * 0.46f);
    const float  radius = 22.0f * scale_;
    for (int ring = 4; ring >= 1; ring--) {
        draw->AddCircleFilled(moon, radius + static_cast<float>(ring) * 5.0f * scale_, Packed(kMoon, 0.035f));
    }
    draw->AddCircleFilled(moon, radius, Packed(kMoon), 48);
    // The bite is the sky as it is behind the moon, with the glow's light on it, so the crescent's dark side doesn't show as a disc.
    const auto mix = [](const ImVec4 &a, const ImVec4 &b, float t) {
        return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, 1.0f);
    };
    const float  across = (moon.x - top_left.x) / width;
    const float  down = (moon.y - top_left.y) / height;
    const ImVec4 sky = mix(mix(Rgb(kNightHigh), Rgb(kNightBlue), across), Rgb(kNight), down);
    draw->AddCircleFilled(ImVec2(moon.x - radius * 0.42f, moon.y - radius * 0.22f), radius * 0.9f,
                          ImGui::ColorConvertFloat4ToU32(mix(sky, Rgb(kMoon), 0.12f)), 48);
    draw->AddLine(ImVec2(top_left.x, bottom_right.y - 1.0f), ImVec2(bottom_right.x, bottom_right.y - 1.0f), Packed(kGold, 0.45f),
                  1.0f * scale_);

    const ImVec2 text(top_left.x + style.WindowPadding.x + 4.0f * scale_, top_left.y + 14.0f * scale_);
    draw->AddText(fonts.title, fonts.title->FontSize, ImVec2(text.x + 1.5f * scale_, text.y + 2.0f * scale_), Packed(0x000000, 0.45f),
                  "Noktus Nimbus");
    draw->AddText(fonts.title, fonts.title->FontSize, text, Packed(kMoon), "Noktus Nimbus");
    draw->AddText(fonts.caption, fonts.caption->FontSize, ImVec2(text.x + 2.0f * scale_, text.y + fonts.title->FontSize + 4.0f * scale_),
                  Packed(0xB9C0D6), line);
    ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, bottom_right.y + style.ItemSpacing.y));
}

bool PrimaryButton(const Fonts &fonts, const char *label, ImVec2 size) {
    ImGui::PushFont(fonts.strong);
    ImGui::PushStyleColor(ImGuiCol_Button, Rgb(kGold));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Rgb(kGoldHover));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, Rgb(kGoldActive));
    ImGui::PushStyleColor(ImGuiCol_Text, Rgb(kGoldText));
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, Rgb(kGoldText));
    const bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleColor(5);
    ImGui::PopFont();
    return pressed;
}

void StepMarks(const Fonts &fonts, std::span<const char *const> steps, int current) {
    ImDrawList  *draw = ImGui::GetWindowDrawList();
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const float  radius = 11.0f * scale_;
    // Each step owns an equal part of the line, its mark at that part's middle and its name beneath.
    const float gap = ImGui::GetContentRegionAvail().x / static_cast<float>(steps.size());
    const float middle = start.y + radius;
    for (std::size_t i = 0; i < steps.size(); i++) {
        const int    step = static_cast<int>(i);
        const ImVec2 centre(start.x + gap * (static_cast<float>(i) + 0.5f), middle);
        if (i + 1 < steps.size()) {
            draw->AddLine(ImVec2(centre.x + radius + 6.0f * scale_, middle), ImVec2(centre.x + gap - radius - 6.0f * scale_, middle),
                          Packed(step < current ? kGold : 0x2A3352), 2.0f * scale_);
        }
        const bool lit = step <= current;
        draw->AddCircleFilled(centre, radius, Packed(lit ? kGold : kPanel), 32);
        if (!lit) {
            draw->AddCircle(centre, radius, Packed(0x3A4568), 32, 1.5f * scale_);
        }
        char number[4] = {static_cast<char>('1' + step), '\0'};
        const ImVec2 size = fonts.strong->CalcTextSizeA(fonts.strong->FontSize, 1000.0f, 0.0f, number);
        draw->AddText(fonts.strong, fonts.strong->FontSize, ImVec2(centre.x - size.x * 0.5f, centre.y - size.y * 0.5f),
                      Packed(lit ? kGoldText : kTextDim), number);
        ImFont      *font = step == current ? fonts.strong : fonts.body;
        const ImVec2 name = font->CalcTextSizeA(font->FontSize, 1000.0f, 0.0f, steps[i]);
        draw->AddText(font, font->FontSize, ImVec2(centre.x - name.x * 0.5f, middle + radius + 5.0f * scale_),
                      Packed(step == current ? kText : kTextDim), steps[i]);
    }
    ImGui::Dummy(ImVec2(gap * static_cast<float>(steps.size()), radius * 2.0f + 5.0f * scale_ + fonts.body->FontSize));
}

void Heading(const Fonts &fonts, const char *text) {
    ImGui::PushFont(fonts.strong);
    ImGui::TextUnformatted(text);
    ImGui::PopFont();
}

ImVec4 ProblemColour() {
    return Rgb(kProblem);
}

} // namespace noktus::launcher
