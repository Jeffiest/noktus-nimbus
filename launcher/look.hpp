#pragma once

// How the launcher looks (docs/LAUNCHER_PLAN.md, "The look"): a night sky over the game's name, Source Sans for its words, warm gold for
// the one thing each page is for. None of the disc's own art: that stays on the player's machine.

#include <filesystem>
#include <span>

#include <imgui.h>

namespace noktus::launcher {

struct Fonts {
    ImFont *body = nullptr;
    ImFont *strong = nullptr;  // the same, semibold: headings and the main buttons
    ImFont *title = nullptr;   // the game's name in the header
    ImFont *caption = nullptr; // the line under it
};

/**
 * Sets the theme and loads the fonts for a display `scale` times the usual density. The header's title is in the game's own title font
 * when it's at `title_font` (Chronicle ships it beside the game), else in Source Sans.
 */
Fonts ApplyLook(float scale, const std::filesystem::path &title_font);

/** The header across the window's top: the night sky, the game's name, and `line` beneath it. */
void DrawHeader(const Fonts &fonts, const char *line);

/** A page's main button, in gold. A zero size fits the label. */
bool PrimaryButton(const Fonts &fonts, const char *label, ImVec2 size = ImVec2(0.0f, 0.0f));

/** The wizard's steps along a line, those before `current` done, `current` lit (counting from 0). */
void StepMarks(const Fonts &fonts, std::span<const char *const> steps, int current);

/** A heading in the page's own words. */
void Heading(const Fonts &fonts, const char *text);

/** The colour for a problem's words. */
ImVec4 ProblemColour();

} // namespace noktus::launcher
