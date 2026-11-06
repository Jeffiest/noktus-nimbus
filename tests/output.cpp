#include <cmath>
#include <cstdio>
#include <map>
#include <vector>

#include "test_window.hpp"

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
    }
    std::puts(g_failures == 0 ? "output: passed" : "output: FAILED");
    return g_failures == 0 ? 0 : 1;
}
