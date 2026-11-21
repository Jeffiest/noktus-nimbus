#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <format>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "test_window.hpp"
#include "vulkan/gpu.hpp"

// What the output pass does to a finished picture, read as a window gets it.
namespace {

int g_failures = 0;

void Check(const char *what, bool passed) {
    std::printf("%s %s\n", passed ? "ok    " : "FAILED", what);
    g_failures += passed ? 0 : 1;
}

// How many pixels of each red level a picture cleared to this level holds.
std::map<int, std::size_t> Levels(noktus::Renderer &renderer, float level) {
    const float value = level / 255.0f;
    renderer.BeginTick();
    renderer.Clear({value, value, value, 1.0f}, true, 0.0f, true, std::nullopt);
    renderer.EndTick();
    std::uint32_t                    width = 0;
    std::uint32_t                    height = 0;
    const std::vector<std::uint8_t>  pixels = noktus::ReadScreen(renderer, &width, &height);
    std::map<int, std::size_t>       levels;
    for (std::size_t i = 0; i < pixels.size(); i += 4) {
        levels[pixels[i]]++;
    }
    return levels;
}

void Fill(noktus::Renderer &renderer, noktus::Color color) {
    renderer.BeginTick();
    renderer.Clear(color, true, 0.0f, true, std::nullopt);
    renderer.EndTick();
}

// A picture of one colour as HDR10 sends it: each channel's 10-bit codes, lowest and highest.
struct Codes {
    std::array<int, 3> lowest = {1023, 1023, 1023};
    std::array<int, 3> highest = {0, 0, 0};
};

Codes Hdr10Codes(noktus::Renderer &renderer, noktus::Color color) {
    Fill(renderer, color);
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadOutput(renderer, noktus::DisplayOutput::Hdr10, &width, &height);
    Codes                           codes;
    for (std::size_t i = 0; i + 4 <= pixels.size(); i += 4) {
        std::uint32_t word = 0;
        std::memcpy(&word, &pixels[i], sizeof(word));
        for (std::size_t channel = 0; channel < 3; channel++) {
            const int code = static_cast<int>((word >> (channel * 10)) & 1023u);
            codes.lowest[channel] = std::min(codes.lowest[channel], code);
            codes.highest[channel] = std::max(codes.highest[channel], code);
        }
    }
    return codes;
}

double PqFromNits(double nits) {
    const double power = std::pow(nits / 10000.0, 2610.0 / 16384.0);
    return std::pow((3424.0 / 4096.0 + 2413.0 / 128.0 * power) / (1.0 + 2392.0 / 128.0 * power), 2523.0 / 32.0);
}

double NitsFromPq(double signal) {
    const double power = std::pow(signal, 32.0 / 2523.0);
    return 10000.0 * std::pow(std::max(power - 3424.0 / 4096.0, 0.0) / (2413.0 / 128.0 - 2392.0 / 128.0 * power), 16384.0 / 2610.0);
}

bool NearCode(const Codes &codes, std::size_t channel, double nits) {
    const double code = PqFromNits(nits) * 1023.0;
    return std::fabs(codes.lowest[channel] - code) <= 1.0 && std::fabs(codes.highest[channel] - code) <= 1.0;
}

float FromHalf(std::uint16_t half) {
    const int exponent = (half >> 10) & 31;
    const int mantissa = half & 1023;
    const float value = exponent == 0 ? std::ldexp(static_cast<float>(mantissa), -24) : std::ldexp(static_cast<float>(mantissa + 1024), exponent - 25);
    return (half & 0x8000) != 0 ? -value : value;
}

std::array<float, 3> ScRgb(noktus::Renderer &renderer, noktus::Color color) {
    Fill(renderer, color);
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadOutput(renderer, noktus::DisplayOutput::ScRgb, &width, &height);
    std::array<std::uint16_t, 4>    halves = {};
    std::memcpy(halves.data(), pixels.data(), sizeof(halves));
    return {FromHalf(halves[0]), FromHalf(halves[1]), FromHalf(halves[2])};
}

// The red code HDR10 sends at a point of the window, given as a share of its width and height.
int Hdr10At(noktus::Renderer &renderer, float across, float down) {
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadOutput(renderer, noktus::DisplayOutput::Hdr10, &width, &height);
    const std::size_t               at = (static_cast<std::size_t>(static_cast<float>(height) * down) * width + static_cast<std::size_t>(static_cast<float>(width) * across)) * 4;
    std::uint32_t                   word = 0;
    if (at + 4 <= pixels.size()) {
        std::memcpy(&word, &pixels[at], sizeof(word));
    }
    return static_cast<int>(word & 1023u);
}

bool NearPq(int code, double nits) {
    return std::fabs(code - PqFromNits(nits) * 1023.0) <= 1.0;
}

double Mean(const std::map<int, std::size_t> &levels) {
    double sum = 0.0;
    double count = 0.0;
    for (const auto &[level, pixels] : levels) {
        sum += static_cast<double>(level) * static_cast<double>(pixels);
        count += static_cast<double>(pixels);
    }
    return sum / count;
}

} // namespace

int main() {
    TestWindow         window;
    noktus::VulkanHost host = window.Host();
    {
        auto renderer = noktus::CreateVulkanRenderer(host);
        bool exact = true;
        for (int level = 0; level < 256; level++) {
            const auto levels = Levels(*renderer, static_cast<float>(level));
            exact = exact && levels.size() == 1 && levels.begin()->first == level;
        }
        Check("every exact level stays exact, black and white among them", exact);

        const auto between = Levels(*renderer, 100.5f);
        Check("a value between levels spreads over the two", between.size() == 2 && between.contains(100) && between.contains(101));
        Check("and lands near the value: noise under a step can't reach it exactly", std::fabs(Mean(between) - 100.5) < 0.15);
        const auto nearer = Levels(*renderer, 100.25f);
        Check("nearer one level, it leans that way", Mean(nearer) > 100.0 && Mean(nearer) < Mean(between));
        const auto dark = Levels(*renderer, 0.4f);
        Check("the darkest values dither too, and never go below black", dark.contains(0) && dark.contains(1) && dark.size() == 2);
        // Colours run to nearly 2 in this game, and a blend past 1 would be another blend altogether: alpha 1.5 would take away from what's underneath.
        const noktus::Color strong = {0.4f, 0.4f, 0.4f, 1.5f};
        const noktus::Vertex2D quad[4] = {{.x = 0, .y = 0, .color = strong}, {.x = 640, .y = 0, .color = strong}, {.x = 640, .y = 480, .color = strong}, {.x = 0, .y = 480, .color = strong}};
        noktus::Draw2D draw;
        draw.vertices = quad;
        draw.material.blend = noktus::Blend::Alpha;
        draw.material.fogged = false;
        renderer->BeginTick();
        renderer->Clear({1.0f, 1.0f, 1.0f, 1.0f}, true, 0.0f, true, std::nullopt);
        renderer->Draw(draw);
        renderer->EndTick();
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        const std::vector<std::uint8_t> blended = noktus::ReadScreen(*renderer, &width, &height);
        const std::size_t               middle = (static_cast<std::size_t>(height / 2) * width + width / 2) * 4;
        Check("alpha past 1 blends as 1, as an 8-bit target takes it", middle < blended.size() && blended[middle] == 102);

        const auto too_bright = Levels(*renderer, 300.0f);
        Check("past white is white", too_bright.size() == 1 && too_bright.begin()->first == 255);

        // HDR. The default brightness: SDR's white at 203 nits, the peak at 1000.
        const Codes black = Hdr10Codes(*renderer, {0.0f, 0.0f, 0.0f, 1.0f});
        Check("HDR10's black is code 0, everywhere", black.highest == std::array<int, 3>{0, 0, 0});
        const Codes below_black = Hdr10Codes(*renderer, {-0.5f, -0.5f, -0.5f, 1.0f});
        Check("and so is what falls below black", below_black.highest == std::array<int, 3>{0, 0, 0});
        const Codes white = Hdr10Codes(*renderer, {1.0f, 1.0f, 1.0f, 1.0f});
        Check("SDR's white is paper white", NearCode(white, 0, 203.0) && NearCode(white, 1, 203.0) && NearCode(white, 2, 203.0));
        const Codes grey = Hdr10Codes(*renderer, {0.5f, 0.5f, 0.5f, 1.0f});
        Check("mid-tones decode with gamma 2.2", NearCode(grey, 0, 203.0 * std::pow(0.5, 2.2)));
        const Codes red = Hdr10Codes(*renderer, {1.0f, 0.0f, 0.0f, 1.0f});
        Check("Rec.709's red stays that red in Rec.2020's colours", NearCode(red, 0, 203.0 * 0.627403896) && NearCode(red, 1, 203.0 * 0.069097289) && NearCode(red, 2, 203.0 * 0.016391439));
        const Codes green = Hdr10Codes(*renderer, {0.0f, 1.0f, 0.0f, 1.0f});
        Check("and its green", NearCode(green, 0, 203.0 * 0.329283038) && NearCode(green, 1, 203.0 * 0.919540395) && NearCode(green, 2, 203.0 * 0.088013308));
        const Codes blue = Hdr10Codes(*renderer, {0.0f, 0.0f, 1.0f, 1.0f});
        Check("and its blue", NearCode(blue, 0, 203.0 * 0.043313066) && NearCode(blue, 1, 203.0 * 0.011362316) && NearCode(blue, 2, 203.0 * 0.895595253));

        bool matches_sdr = true;
        double most_off = 0.0;
        for (int level = 1; level < 256; level++) {
            const float value = static_cast<float>(level) / 255.0f;
            const Codes codes = Hdr10Codes(*renderer, {value, value, value, 1.0f});
            const double shown = std::pow(NitsFromPq(codes.lowest[0] / 1023.0) / 203.0, 1.0 / 2.2) * 255.0;
            most_off = std::max(most_off, std::fabs(shown - level));
            matches_sdr = matches_sdr && std::fabs(shown - level) < 1.0;
        }
        std::printf("       every SDR level through HDR10 and back: off by at most %.3f of a level\n", most_off);
        Check("every SDR level looks as it does in SDR, to within a level", matches_sdr);

        const Codes bright = Hdr10Codes(*renderer, {1.3f, 1.3f, 1.3f, 1.0f});
        const Codes brighter = Hdr10Codes(*renderer, {2.0f, 2.0f, 2.0f, 1.0f});
        const Codes brightest = Hdr10Codes(*renderer, {1000.0f, 1000.0f, 1000.0f, 1.0f});
        Check("past white gets brighter", bright.lowest[0] > white.highest[0] && brighter.lowest[0] > bright.highest[0]);
        Check("up to the peak, and never past it", NearCode(brightest, 0, 1000.0));

        // Halfway between two codes, where dithering has to show and can't reach a third.
        const float between_value = static_cast<float>(std::pow(NitsFromPq(400.5 / 1023.0) / 203.0, 1.0 / 2.2));
        const Codes between_codes = Hdr10Codes(*renderer, {between_value, between_value, between_value, 1.0f});
        Check("10 bits dither across two levels, and no more", between_codes.lowest[0] == 400 && between_codes.highest[0] == 401);

        const std::array<float, 3> scrgb_black = ScRgb(*renderer, {0.0f, 0.0f, 0.0f, 1.0f});
        Check("scRGB's black is 0", scrgb_black == std::array<float, 3>{0.0f, 0.0f, 0.0f});
        const std::array<float, 3> scrgb_white = ScRgb(*renderer, {1.0f, 1.0f, 1.0f, 1.0f});
        Check("scRGB's 1 is 80 nits", std::fabs(scrgb_white[0] - 203.0f / 80.0f) < 0.005f);
        const std::array<float, 3> scrgb_red = ScRgb(*renderer, {1.0f, 0.0f, 0.0f, 1.0f});
        Check("and it keeps Rec.709's colours", std::fabs(scrgb_red[0] - 203.0f / 80.0f) < 0.005f && scrgb_red[1] == 0.0f && scrgb_red[2] == 0.0f);

        noktus::SetHdrBrightness(*renderer, 100.0f, 400.0f);
        const Codes dimmer = Hdr10Codes(*renderer, {1.0f, 1.0f, 1.0f, 1.0f});
        const Codes dimmer_peak = Hdr10Codes(*renderer, {1000.0f, 1000.0f, 1000.0f, 1.0f});
        Check("paper white and peak follow what's set", NearCode(dimmer, 0, 100.0) && NearCode(dimmer_peak, 0, 400.0));
        noktus::SetHdrBrightness(*renderer, 500.0f, 400.0f);
        const Codes held = Hdr10Codes(*renderer, {1.0f, 1.0f, 1.0f, 1.0f});
        Check("paper white is held to the peak", NearCode(held, 0, 400.0));

        // Patches, for setting the peak by eye: the whole frame at the most HDR10 holds, and a square in the middle past the peak.
        noktus::SetHdrBrightness(*renderer, 100.0f, 400.0f);
        const noktus::HdrPatch patches[2] = {{.x = 0.0f, .y = 0.0f, .width = 640.0f, .height = 480.0f, .nits = 10000.0f}, {.x = 300.0f, .y = 220.0f, .width = 40.0f, .height = 40.0f, .nits = 600.0f}};
        noktus::SetHdrPatches(*renderer, patches);
        Fill(*renderer, {0.5f, 0.5f, 0.5f, 1.0f});
        Check("a patch is sent at its own nits, past the peak", NearPq(Hdr10At(*renderer, 0.5f, 0.5f), 600.0));
        Check("and a later one goes over an earlier one, which shows round it", Hdr10At(*renderer, 0.5f, 0.25f) == 1023);
        Check("SDR shows no patches", Levels(*renderer, 128.0f).size() == 1);
        const std::array<float, 3> scrgb_patch = ScRgb(*renderer, {0.5f, 0.5f, 0.5f, 1.0f});
        Check("scRGB sends a patch's nits too", std::fabs(scrgb_patch[0] - 10000.0f / 80.0f) < 0.1f);
        noktus::SetHdrPatches(*renderer, {});
        Fill(*renderer, {1.0f, 1.0f, 1.0f, 1.0f});
        Check("taken away, the picture is back", NearPq(Hdr10At(*renderer, 0.5f, 0.5f), 100.0) && NearPq(Hdr10At(*renderer, 0.5f, 0.25f), 100.0));
        const noktus::HdrPatch three[3] = {};
        bool refused = false;
        try {
            noktus::SetHdrPatches(*renderer, three);
        } catch (const std::invalid_argument &) {
            refused = true;
        }
        Check("more patches than can be shown are refused", refused);

        // The pass each draw was given in reaches the tick, and is kept from tick to tick until another is named.
        renderer->BeginTick();
        renderer->SetPass(noktus::Pass::Ground);
        renderer->Clear({0.0f, 0.0f, 0.0f, 1.0f}, true, 0.0f, true, std::nullopt);
        renderer->Draw(draw);
        renderer->Draw(draw);
        renderer->SetPass(noktus::Pass::Overlay);
        renderer->Draw(draw);
        renderer->EndTick();
        const std::vector<noktus::PassStretch> named = noktus::TickPasses(*renderer);
        Check("a tick's passes are the ones it was drawn in", named.size() == 2 && named[0].pass == noktus::Pass::Ground && named[0].draws == 2 && named[1].pass == noktus::Pass::Overlay &&
                                                               named[1].draws == 1);
        renderer->BeginTick();
        renderer->Draw(draw);
        renderer->EndTick();
        const std::vector<noktus::PassStretch> kept = noktus::TickPasses(*renderer);
        Check("and the last one named carries on into the next tick", kept.size() == 1 && kept[0].pass == noktus::Pass::Overlay);

        // Steps reach the tick with what they read and write; beginning one ends the last, and the tick's end ends one left open.
        {
            const noktus::SurfaceId grab = renderer->Surface({.width = 64, .height = 64});
            renderer->BeginTick();
            renderer->Draw(draw);
            renderer->BeginStep(noktus::Step::Water);
            renderer->GrabScreen(grab);
            renderer->BeginStep(noktus::Step::DepthReads);
            renderer->EndStep();
            renderer->EndStep(); // none open: nothing
            renderer->BeginStep(noktus::Step::DepthOfField);
            renderer->Draw(draw);
            renderer->EndTick();
            const std::vector<noktus::StepReport> steps = noktus::TickSteps(*renderer);
            Check("a tick's steps are reported in order, each ended by the next or by the tick",
                  steps.size() == 3 && steps[0].step == noktus::Step::Water && steps[0].commands == 1 && steps[1].step == noktus::Step::DepthReads && steps[1].commands == 0 &&
                      steps[2].step == noktus::Step::DepthOfField && steps[2].commands == 1);
            // The draw is an alpha blend, which reads what it blends onto.
            Check("with what they were found to read and write",
                  steps[0].reads_screen && steps[0].textures_written == 1 && !steps[0].writes_screen && steps[2].writes_screen && steps[2].reads_screen);
            renderer->BeginTick();
            renderer->Draw(draw);
            renderer->EndTick();
            Check("and a tick without steps reports none", noktus::TickSteps(*renderer).empty());
            renderer->DestroyTexture(renderer->SurfaceTexture(grab));
        }
        Check("every pipeline drawn with here was made ahead", noktus::TakePace(*renderer).late_pipelines == 0);

        // The GPU's time by pass: a frame's spans add up to the whole, and a pass that drew nothing took none of it.
        for (int i = 0; i < 4; i++) {
            renderer->BeginTick();
            renderer->SetPass(noktus::Pass::Ground);
            renderer->Clear({0.0f, 0.0f, 0.0f, 1.0f}, true, 0.0f, true, std::nullopt);
            renderer->Draw(draw);
            renderer->SetPass(noktus::Pass::Overlay);
            renderer->Draw(draw);
            renderer->EndTick();
        }
        const noktus::GpuTimes gpu = noktus::TakePace(*renderer).gpu;
        if (gpu.measured) {
            double spans = gpu.mean_finish + gpu.mean_shadows + gpu.mean_occlusion + gpu.mean_reflection + gpu.mean_probe;
            for (const double pass : gpu.mean_pass) {
                spans += pass;
            }
            const auto of = [&](noktus::Pass pass) { return gpu.mean_pass[static_cast<std::size_t>(pass)]; };
            Check("frames drawn are timed on the GPU", gpu.frames >= 2 && gpu.mean_frame > 0.0 && gpu.worst_frame >= gpu.mean_frame);
            Check("and their passes, the work before the scene and finishing add up to the whole", std::fabs(spans - gpu.mean_frame) < 1e-6);
            Check("a pass that drew took some of it, and one that didn't took none", of(noktus::Pass::Ground) > 0.0 && of(noktus::Pass::Sky) == 0.0 && of(noktus::Pass::Menu) == 0.0);
            const noktus::GpuTimes again = noktus::TakePace(*renderer).gpu;
            Check("a report starts a new count", again.frames == 0 && again.mean_frame == 0.0 && again.mean_pass[static_cast<std::size_t>(noktus::Pass::Ground)] == 0.0);
        } else {
            Check("a GPU that can't time its work reports nothing", gpu.frames == 0 && gpu.mean_frame == 0.0);
        }

        // The interface goes to a target of its own, laid over the screen: alpha, additive and opaque draws there give what drawing straight on gives, to within
        // rounding, and a fade after them still covers them.
        const auto quad_of = [](float left, float top, float right, float bottom, noktus::Color color) {
            return std::array<noktus::Vertex2D, 4>{{{.x = left, .y = top, .color = color}, {.x = right, .y = top, .color = color}, {.x = right, .y = bottom, .color = color},
                                                    {.x = left, .y = bottom, .color = color}}};
        };
        const auto interface_picture = [&](noktus::Layer2D layer, bool fade) {
            const auto     back = quad_of(0, 0, 640, 480, {0.2f, 0.5f, 0.3f, 1.0f});
            const auto     glass = quad_of(100, 100, 400, 300, {0.9f, 0.3f, 0.1f, 0.6f});
            const auto     glow = quad_of(200, 150, 500, 350, {0.2f, 0.2f, 0.6f, 0.5f});
            const auto     solid = quad_of(300, 250, 350, 280, {0.1f, 0.7f, 0.9f, 0.4f});
            const auto     dark = quad_of(0, 0, 640, 480, {0.0f, 0.0f, 0.0f, 0.5f});
            noktus::Draw2D draw2d;
            draw2d.material.fogged = false;
            draw2d.material.depth_test = noktus::DepthTest::Always;
            draw2d.material.depth_write = false;
            draw2d.material.blend = noktus::Blend::Alpha;
            renderer->BeginTick();
            renderer->Clear({0.0f, 0.0f, 0.0f, 1.0f}, true, 0.0f, true, std::nullopt);
            draw2d.layer = noktus::Layer2D::World;
            draw2d.vertices = back;
            renderer->Draw(draw2d);
            draw2d.layer = layer;
            draw2d.vertices = glass;
            renderer->Draw(draw2d);
            draw2d.material.blend = noktus::Blend::Additive;
            draw2d.vertices = glow;
            renderer->Draw(draw2d);
            draw2d.material.blend = noktus::Blend::Opaque;
            draw2d.vertices = solid;
            renderer->Draw(draw2d);
            if (fade) {
                draw2d.layer = noktus::Layer2D::Cover;
                draw2d.material.blend = noktus::Blend::Alpha;
                draw2d.vertices = dark;
                renderer->Draw(draw2d);
            }
            renderer->EndTick();
            std::uint32_t width = 0;
            std::uint32_t height = 0;
            return noktus::ReadScreen(*renderer, &width, &height);
        };
        const auto within_a_level = [](const std::vector<std::uint8_t> &a, const std::vector<std::uint8_t> &b) {
            bool close = a.size() == b.size() && !a.empty();
            for (std::size_t i = 0; close && i < a.size(); i += 4) {
                for (std::size_t c = 0; c < 3; c++) {
                    close = close && std::abs(static_cast<int>(a[i + c]) - static_cast<int>(b[i + c])) <= 1;
                }
            }
            return close;
        };
        Check("interface draws through their own target look as drawn straight on", within_a_level(interface_picture(noktus::Layer2D::Ui, false), interface_picture(noktus::Layer2D::World, false)));
        Check("and a fade after them still covers them", within_a_level(interface_picture(noktus::Layer2D::Ui, true), interface_picture(noktus::Layer2D::World, true)));
        {
            // The menus' depth is the interface's own: a depth clear in the Menu pass leaves the scene's depth holding the world.
            const auto     near_red = quad_of(0, 0, 640, 480, {1.0f, 0.0f, 0.0f, 1.0f});
            auto           far_blue = quad_of(0, 0, 640, 480, {0.0f, 0.0f, 1.0f, 1.0f});
            auto           red = near_red;
            for (auto &vertex : red) {
                vertex.depth = 1.0f;
            }
            for (auto &vertex : far_blue) {
                vertex.depth = 0.5f;
            }
            noktus::Draw2D world;
            world.layer = noktus::Layer2D::World;
            world.material.fogged = false;
            world.material.depth_test = noktus::DepthTest::NearerOrEqual;
            world.material.depth_write = true;
            renderer->BeginTick();
            renderer->SetPass(noktus::Pass::Ground);
            renderer->Clear({0.0f, 0.0f, 0.0f, 1.0f}, true, 0.0f, true, std::nullopt);
            world.vertices = red;
            renderer->Draw(world);
            renderer->SetPass(noktus::Pass::Menu);
            renderer->Clear({}, false, 0.0f, true, std::nullopt);
            renderer->SetPass(noktus::Pass::Ground);
            world.vertices = far_blue;
            renderer->Draw(world);
            renderer->EndTick();
            std::uint32_t                   width = 0;
            std::uint32_t                   height = 0;
            const std::vector<std::uint8_t> shown = noktus::ReadScreen(*renderer, &width, &height);
            const std::size_t               at = (static_cast<std::size_t>(height / 2) * width + width / 2) * 4;
            Check("a depth clear in the Menu pass leaves the scene's depth as the world left it", at + 2 < shown.size() && shown[at] == 255 && shown[at + 2] == 0);

            // The interface's depth starts as the scene's: a menu's model drawn before any of its clears is still hidden by the world. A draw of the Menu pass that
            // stays on the screen tests against the interface's depth, which the menu cleared, while the world's next draw still sees the world.
            constexpr noktus::Mat4 identity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            renderer->SetCamera({identity, identity});
            const noktus::Color                 green = {0.0f, 1.0f, 0.0f, 1.0f};
            const std::array<noktus::Vertex3D, 4> plane = {{{.position = {-1, -1, 0.5f}, .color = green},
                                                            {.position = {1, -1, 0.5f}, .color = green},
                                                            {.position = {1, 1, 0.5f}, .color = green},
                                                            {.position = {-1, 1, 0.5f}, .color = green}}};
            constexpr std::array<std::uint32_t, 6> indices = {0, 1, 2, 0, 2, 3};
            noktus::MeshDraw                      model;
            model.transform = model.local = model.projection = identity;
            model.material.lit = false;
            model.material.fogged = false;
            model.material.depth_test = noktus::DepthTest::NearerOrEqual;
            model.material.depth_write = true;
            model.vertex_colors = true;
            model.index_count = 6;
            auto blue_menu = quad_of(0, 0, 640, 480, {0.0f, 0.0f, 1.0f, 1.0f});
            auto yellow = quad_of(0, 0, 640, 480, {1.0f, 1.0f, 0.0f, 1.0f});
            for (auto &vertex : blue_menu) {
                vertex.depth = 0.5f;
            }
            for (auto &vertex : yellow) {
                vertex.depth = 0.5f;
            }
            const auto picture_middle = [&] {
                std::uint32_t                   w = 0;
                std::uint32_t                   h = 0;
                const std::vector<std::uint8_t> read = noktus::ReadScreen(*renderer, &w, &h);
                const std::size_t               middle = (static_cast<std::size_t>(h / 2) * w + w / 2) * 4;
                return middle + 2 < read.size() ? std::array<int, 3>{read[middle], read[middle + 1], read[middle + 2]} : std::array<int, 3>{-1, -1, -1};
            };
            renderer->BeginTick();
            renderer->SetPass(noktus::Pass::Ground);
            renderer->Clear({0.0f, 0.0f, 0.0f, 1.0f}, true, 0.0f, true, std::nullopt);
            world.vertices = red;
            renderer->Draw(world);
            renderer->SetPass(noktus::Pass::Menu);
            renderer->Draw(plane, indices, model);
            renderer->EndTick();
            Check("a menu's model before any of its clears is still hidden by the world", picture_middle() == std::array<int, 3>{255, 0, 0});
            renderer->BeginTick();
            renderer->SetPass(noktus::Pass::Ground);
            renderer->Clear({0.0f, 0.0f, 0.0f, 1.0f}, true, 0.0f, true, std::nullopt);
            world.vertices = red;
            renderer->Draw(world);
            renderer->SetPass(noktus::Pass::Menu);
            renderer->Clear({}, false, 0.0f, true, std::nullopt);
            world.vertices = blue_menu;
            renderer->Draw(world);
            renderer->SetPass(noktus::Pass::Ground);
            world.vertices = yellow;
            renderer->Draw(world);
            renderer->EndTick();
            Check("a Menu draw on the screen tests against the menu's depth, and the world's next against the world's", picture_middle() == std::array<int, 3>{0, 0, 255});

            // A town's frame starts with the game's clear in the Menu pass, before anything is drawn: the interface's depth is then the frame's clear, made by clearing
            // rather than copying the scene's, and a menu model after the world still draws over it.
            renderer->BeginTick();
            renderer->SetPass(noktus::Pass::Menu);
            renderer->Clear({0.0f, 0.0f, 0.0f, 1.0f}, true, 0.0f, true, std::nullopt);
            renderer->SetPass(noktus::Pass::Ground);
            world.vertices = red;
            renderer->Draw(world);
            renderer->SetPass(noktus::Pass::Menu);
            renderer->Draw(plane, indices, model);
            renderer->EndTick();
            const auto start_middle = picture_middle();
            Check("a Menu clear before anything's drawn gives the interface the frame's own clear", start_middle[0] == 0 && start_middle[1] > 0 && start_middle[2] == 0); // the model's green over the world's red

            // The world drawn into a surface sharing the scene's depth changes that depth too, so a menu model after it is hidden as on the screen.
            const noktus::SurfaceId shared = renderer->Surface({.width = 640, .height = 480, .shares_scene_depth = true});
            renderer->BeginTick();
            renderer->DrawTo(shared);
            renderer->SetPass(noktus::Pass::Ground);
            world.vertices = red;
            renderer->Draw(world);
            renderer->DrawTo(noktus::SurfaceId::None);
            renderer->SetPass(noktus::Pass::Menu);
            renderer->Draw(plane, indices, model);
            renderer->EndTick();
            const auto shared_middle = picture_middle();
            Check("a menu model after the world drawn into a surface sharing the scene's depth is still hidden", shared_middle[1] == 0);
            renderer->DestroyTexture(renderer->SurfaceTexture(shared));
        }
        {
            // Laid on the screen, never on a surface being drawn to when the frame ends.
            const noktus::SurfaceId aside = renderer->Surface({.width = 64, .height = 64});
            const auto              mark = quad_of(0, 0, 640, 480, {0.0f, 0.0f, 1.0f, 1.0f});
            noktus::Draw2D          over;
            over.material.fogged = false;
            over.material.depth_test = noktus::DepthTest::Always;
            over.material.depth_write = false;
            over.layer = noktus::Layer2D::Ui;
            over.vertices = mark;
            renderer->BeginTick();
            renderer->Clear({0.0f, 0.0f, 0.0f, 1.0f}, true, 0.0f, true, std::nullopt);
            renderer->Draw(over);
            renderer->DrawTo(aside);
            renderer->EndTick();
            std::uint32_t                   width = 0;
            std::uint32_t                   height = 0;
            const std::vector<std::uint8_t> shown = noktus::ReadScreen(*renderer, &width, &height);
            const std::size_t               at = (static_cast<std::size_t>(height / 2) * width + width / 2) * 4;
            Check("the interface goes on the screen even when a surface is being drawn to as the frame ends", at + 2 < shown.size() && shown[at + 2] == 255 && shown[at] == 0);
            renderer->DestroyTexture(renderer->SurfaceTexture(aside));
        }

        // A draw's class takes what its texture holds at every level, and a texture copied into is no longer known.
        const auto class_of = [&](noktus::TextureId texture) {
            noktus::TakeClassTally(*renderer);
            noktus::Draw2D solid_draw = draw;
            solid_draw.layer = noktus::Layer2D::World;
            solid_draw.material.albedo = texture;
            solid_draw.material.filter = noktus::Filter::Nearest;
            solid_draw.material.depth_write = true;
            renderer->BeginTick();
            renderer->Draw(solid_draw);
            renderer->EndTick();
            const std::vector<noktus::ClassTally> tally = noktus::TakeClassTally(*renderer);
            return tally.size() == 1 ? tally[0].draw_class : noktus::DrawClass::Count;
        };
        const std::vector<std::uint8_t> solid_pixels(4 * 4 * 4, 255);
        const noktus::TextureId          mipped = renderer->CreateTexture({.width = 4, .height = 4, .levels = 2});
        renderer->UpdateTexture(mipped, 0, {0, 0, 4, 4}, solid_pixels);
        Check("a texture is unseen while a level of it is still clear", class_of(mipped) == noktus::DrawClass::Transparent);
        renderer->UpdateTexture(mipped, 1, {0, 0, 2, 2}, std::span(solid_pixels).first(16));
        Check("and known once every level has had a whole picture", class_of(mipped) == noktus::DrawClass::Opaque);
        renderer->Blit(mipped, {0, 0, 1, 1}, mipped, {1, 1, 1, 1}, noktus::Filter::Nearest);
        Check("and unseen again once it's copied into", class_of(mipped) == noktus::DrawClass::Transparent);
        renderer->DestroyTexture(mipped);

        std::uint32_t read_width = 0;
        std::uint32_t read_height = 0;
        Fill(*renderer, {0.3f, 0.5f, 0.7f, 1.0f});
        Check("reading SDR is reading the screen", noktus::ReadOutput(*renderer, noktus::DisplayOutput::Sdr, &read_width, &read_height) == noktus::ReadScreen(*renderer, &read_width, &read_height));
    }

    using noktus::ChooseSurfaceFormat;
    using noktus::DisplayOutput;
    const VkSurfaceFormatKHR sdr = {VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    const VkSurfaceFormatKHR srgb = {VK_FORMAT_B8G8R8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    const VkSurfaceFormatKHR hdr10 = {VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_HDR10_ST2084_EXT};
    const VkSurfaceFormatKHR scrgb = {VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT};
    const VkSurfaceFormatKHR wrong_hdr10 = {VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_HDR10_ST2084_EXT};
    const auto same = [](VkSurfaceFormatKHR a, VkSurfaceFormatKHR b) { return a.format == b.format && a.colorSpace == b.colorSpace; };
    const std::vector<VkSurfaceFormatKHR> everything = {srgb, sdr, scrgb, hdr10};
    Check("HDR10 is taken when it's offered", same(ChooseSurfaceFormat(everything, DisplayOutput::Hdr10), hdr10));
    Check("scRGB is taken when it's asked for", same(ChooseSurfaceFormat(everything, DisplayOutput::ScRgb), scrgb));
    Check("SDR stays SDR with HDR on offer", same(ChooseSurfaceFormat(everything, DisplayOutput::Sdr), sdr));
    Check("HDR10 falls back to scRGB", same(ChooseSurfaceFormat(std::vector{srgb, sdr, scrgb}, DisplayOutput::Hdr10), scrgb));
    Check("and to SDR", same(ChooseSurfaceFormat(std::vector{srgb, sdr}, DisplayOutput::Hdr10), sdr));
    Check("scRGB doesn't fall to HDR10", same(ChooseSurfaceFormat(std::vector{sdr, hdr10}, DisplayOutput::ScRgb), sdr));
    Check("a colour space in a format it can't use isn't taken", same(ChooseSurfaceFormat(std::vector{wrong_hdr10, sdr}, DisplayOutput::Hdr10), sdr));

    const noktus::HdrBrightness brightness = noktus::HeldBrightness(500.0f, 400.0f);
    Check("brightness is held to the peak", brightness.paper_white == 400.0f && brightness.peak == 400.0f);
    const VkHdrMetadataEXT metadata = noktus::MakeHdrMetadata({203.0f, 750.0f});
    Check("the display is told the peak, and that black is black", metadata.maxLuminance == 750.0f && metadata.maxContentLightLevel == 750.0f && metadata.minLuminance == 0.0f);
    Check("and how bright a whole frame gets", metadata.maxFrameAverageLightLevel == 203.0f);
    Check("in Rec.2020 and D65", metadata.displayPrimaryRed.x == 0.708f && metadata.displayPrimaryRed.y == 0.292f && metadata.displayPrimaryGreen.x == 0.170f && metadata.displayPrimaryGreen.y == 0.797f &&
                                     metadata.displayPrimaryBlue.x == 0.131f && metadata.displayPrimaryBlue.y == 0.046f && metadata.whitePoint.x == 0.3127f && metadata.whitePoint.y == 0.3290f);

    {
        // Each draw in its class's colour, for checking classes by eye: opaque is blue.
        noktus::VulkanHost class_host = window.Host();
        class_host.class_view = true;
        auto                   renderer = noktus::CreateVulkanRenderer(class_host);
        const noktus::Color    white = {1.0f, 1.0f, 1.0f, 1.0f};
        const noktus::Vertex2D quad[4] = {{.x = 0, .y = 0, .color = white}, {.x = 640, .y = 0, .color = white}, {.x = 640, .y = 480, .color = white}, {.x = 0, .y = 480, .color = white}};
        noktus::Draw2D         solid;
        solid.vertices = quad;
        solid.layer = noktus::Layer2D::World;
        solid.material.fogged = false;
        renderer->BeginTick();
        renderer->Clear({0.0f, 0.0f, 0.0f, 1.0f}, true, 0.0f, true, std::nullopt);
        renderer->Draw(solid);
        renderer->EndTick();
        std::uint32_t                   width = 0;
        std::uint32_t                   height = 0;
        const std::vector<std::uint8_t> pixels = noktus::ReadScreen(*renderer, &width, &height);
        const std::size_t               middle = (static_cast<std::size_t>(height / 2) * width + width / 2) * 4;
        Check("the class view draws an opaque draw blue", middle + 2 < pixels.size() && pixels[middle] == 64 && pixels[middle + 1] == 140 && pixels[middle + 2] == 255);
    }

    {
        // Pipelines kept in a file between runs. One that isn't this GPU's is left unused and replaced, rather than trusted.
        const std::filesystem::path cache = std::filesystem::temp_directory_path() / std::format("noktus-output-test-{}.cache", static_cast<long long>(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::ofstream(cache, std::ios::binary) << "not a pipeline cache at all, and long enough to have a header's room";
        noktus::VulkanHost cached_host = window.Host();
        cached_host.pipeline_cache = cache;
        {
            auto renderer = noktus::CreateVulkanRenderer(cached_host);
            Fill(*renderer, {0.5f, 0.5f, 0.5f, 1.0f});
        }
        std::vector<char> written;
        {
            std::ifstream file(cache, std::ios::binary);
            written.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        }
        VkPipelineCacheHeaderVersionOne header = {};
        if (written.size() >= sizeof(header)) {
            std::memcpy(&header, written.data(), sizeof(header));
        }
        // Software drivers can have nothing to keep, and then the file is left alone.
        const std::string_view kept(written.data(), written.size());
        Check("a cache that isn't this GPU's is replaced with one that is, if the driver has one to give",
              (written.size() > sizeof(header) && header.headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE) || kept.starts_with("not a pipeline cache"));
        const auto first_written = std::filesystem::last_write_time(cache);
        {
            auto renderer = noktus::CreateVulkanRenderer(cached_host);
            Fill(*renderer, {0.5f, 0.5f, 0.5f, 1.0f});
            Check("and the next start finds every pipeline in it", noktus::TakePace(*renderer).late_pipelines == 0);
        }
        Check("which isn't written again when nothing was added to it", std::filesystem::last_write_time(cache) == first_written);
        std::error_code removed;
        std::filesystem::remove(cache, removed);
    }

    {
        // A wider window than the frame: the frame is scaled to its height and centred, and a patch goes with it.
        noktus::VulkanHost wide_host = window.Host();
        wide_host.create_surface = {}; // drawn and read with no window, at the size it says
        wide_host.pixel_size = [](std::uint32_t *width, std::uint32_t *height) {
            *width = 1280;
            *height = 720;
        };
        auto               renderer = noktus::CreateVulkanRenderer(wide_host);
        noktus::SetHdrBrightness(*renderer, 100.0f, 400.0f);
        const noktus::HdrPatch left_half = {.x = 0.0f, .y = 0.0f, .width = 320.0f, .height = 480.0f, .nits = 10000.0f};
        noktus::SetHdrPatches(*renderer, std::span(&left_half, 1));
        Fill(*renderer, {1.0f, 1.0f, 1.0f, 1.0f});
        // The frame runs from 160 to 1120 across, so its left half is 160 to 640.
        Check("on a wider window, a patch is placed on the frame, not the window", Hdr10At(*renderer, 0.1f, 0.5f) != 1023 && Hdr10At(*renderer, 0.25f, 0.5f) == 1023 &&
                                                                                     Hdr10At(*renderer, 0.48f, 0.5f) == 1023 && Hdr10At(*renderer, 0.52f, 0.5f) != 1023);
    }

    {
        noktus::VulkanHost hdr_host = window.Host();
        hdr_host.display_output = noktus::DisplayOutput::Hdr10;
        auto               renderer = noktus::CreateVulkanRenderer(hdr_host);
        const std::string  described = noktus::DescribeWindow(*renderer);
        std::printf("       asked for HDR10, got: %s\n", described.c_str());
        const auto offered = [&](VkFormat format, VkColorSpaceKHR space) { return described.find(std::format(" {}/{}", static_cast<int>(format), static_cast<int>(space))) != std::string::npos; };
        const bool  has_hdr10 = offered(VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_HDR10_ST2084_EXT) || offered(VK_FORMAT_A2R10G10B10_UNORM_PACK32, VK_COLOR_SPACE_HDR10_ST2084_EXT);
        const char *expected = has_hdr10 ? ", HDR10," : offered(VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT) ? ", scRGB," : ", SDR,";
        Check("a window gets the best that's offered, and says so", described.find(expected) != std::string::npos);
        const noktus::DisplayOutput shown = noktus::ShownOutput(*renderer);
        Check("and what it's sent is told apart from what was asked for",
              shown == (has_hdr10 ? noktus::DisplayOutput::Hdr10 : std::string_view(expected) == ", scRGB," ? noktus::DisplayOutput::ScRgb : noktus::DisplayOutput::Sdr));
    }
    std::puts(g_failures == 0 ? "output: passed" : "output: FAILED");
    return g_failures == 0 ? 0 : 1;
}
