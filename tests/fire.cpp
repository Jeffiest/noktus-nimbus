#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "test_window.hpp"

// Fires' flames (Renderer::AddFire, step 11): drawn by the renderer as light added to the linear scene, standing up the screen from their foot, hidden
// by what stands nearer the eye.
namespace {

constexpr noktus::Mat4 kIdentity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
// Eye to clip with w the eye's depth and depth one over it, near being more, as Noktus's depth goes. Column by column.
constexpr noktus::Mat4 kPerspective = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0};

int g_failures = 0;

void Check(const char *what, bool passed) {
    std::printf("%s %s\n", passed ? "ok    " : "FAILED", what);
    g_failures += passed ? 0 : 1;
}

struct Seen {
    int  flame = 0;  // a quarter of the way up its flame, in its middle
    int  beside = 0; // 60 pixels to its right, past its width
    long around = 0; // all the light within 80 pixels of its middle
    long around_blue = 0; // the same, of its blue
    std::vector<int> grid; // its flame's box, 8 by 8 points, red
};

struct Asked {
    float wall_at = 0.0f;       // a grey wall square across the middle at this eye depth; 0 for none
    float fire_at = 3.0f;       // the fire's eye depth
    float fog = 1.0f;           // how much of it the fog leaves
    bool  after_finish = false; // given once the frame's light has ended
    float bloom = 0.0f;         // the frame's bloom
    float glow = 0.0f;          // its glow, from its own shape (Fire::glow)
    float size = 1.0f;          // its height and width times this
    float moved = 0.0f;         // moved right by this many pixels
    float calm = 0.0f;          // how calmly it burns (Fire::calm)
    std::uint64_t key = 7;      // who it is: its own phase
    int   ticks = 1;            // given this many ticks running, a sixtieth of a second apart, the last one seen
    noktus::Color hue = {0.0f, 0.0f, 0.0f, 0.0f}; // its hue (Fire::hue)
};

// A fire whose foot stands at eye depth 3 (or as asked), a tenth of the frame's height below its middle, a unit tall and 0.6 wide (a sixth of the frame tall,
// 64 pixels wide), over a black frame. Bloom off unless asked, so the flame is all that's seen.
Seen FireSeen(const Asked &asked) {
    TestWindow         window(640, 480);
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    host.linear = true;
    host.bloom = asked.bloom;
    auto renderer = noktus::CreateVulkanRenderer(host);
    renderer->SetCamera({kIdentity, kPerspective});
    for (int tick = 1; tick < asked.ticks; tick++) {
        renderer->BeginTick();
        renderer->SetPass(noktus::Pass::Effects);
        renderer->AddFire({.key = static_cast<noktus::ObjectKey>(asked.key), .position = {0.0f, 0.1f * asked.fire_at, asked.fire_at}, .height = asked.size,
                           .width = 0.6f * asked.size, .light = {3.0f, 3.0f, 3.0f, 1.0f}, .fog = asked.fog, .calm = asked.calm, .hue = asked.hue});
        renderer->EndTick();
    }
    renderer->BeginTick();
    if (asked.wall_at != 0.0f) {
        const noktus::Color                    colour = {0.4f, 0.4f, 0.4f, 1};
        const float                            z = asked.wall_at;
        const std::array<noktus::Vertex3D, 4>  wall = {noktus::Vertex3D{.position = {-0.5f * z, -0.5f * z, z}, .color = colour}, noktus::Vertex3D{.position = {0.5f * z, -0.5f * z, z}, .color = colour},
                                                       noktus::Vertex3D{.position = {0.5f * z, 0.5f * z, z}, .color = colour}, noktus::Vertex3D{.position = {-0.5f * z, 0.5f * z, z}, .color = colour}};
        constexpr std::array<std::uint32_t, 6> indices = {0, 1, 2, 0, 2, 3};
        noktus::MeshDraw                       draw;
        draw.transform = draw.local = draw.projection = kIdentity;
        draw.material.lit = false;
        draw.material.fogged = false;
        draw.vertex_colors = true;
        draw.index_count = 6;
        renderer->SetPass(noktus::Pass::Ground);
        renderer->Draw(wall, indices, draw);
    }
    if (asked.after_finish) {
        renderer->EndLinearLight();
    }
    renderer->SetPass(noktus::Pass::Effects);
    const float z = asked.fire_at;
    // Eye x over z is the frame's -1 to 1 across its 640 pixels.
    renderer->AddFire({.key = static_cast<noktus::ObjectKey>(asked.key), .position = {asked.moved / 320.0f * z, 0.1f * z, z}, .height = asked.size,
                       .width = 0.6f * asked.size, .light = {3.0f, 3.0f, 3.0f, 1.0f}, .fog = asked.fog, .glow = asked.glow, .calm = asked.calm, .hue = asked.hue});
    renderer->EndTick();
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(*renderer, &width, &height);
    const auto at = [&](std::uint32_t x, std::uint32_t y) { return static_cast<int>(pixels[(static_cast<std::size_t>(y) * width + x) * 4]); };
    // Its foot at 0.55 of the frame's height down; a quarter of its height (a sixth of the frame's, at depth 3) above it.
    const auto flame_y = static_cast<std::uint32_t>((0.55f - 0.25f * (1.0f / z) * 0.5f) * static_cast<float>(height));
    long around = 0;
    long around_blue = 0;
    for (std::uint32_t y = height / 2 - 80; y < height / 2 + 80; y++) {
        for (std::uint32_t x = width / 2 - 80; x < width / 2 + 80; x++) {
            around += at(x, y);
            around_blue += pixels[(static_cast<std::size_t>(y) * width + x) * 4 + 2];
        }
    }
    // Its box: 32 pixels each side of its middle (at depth 3), from its foot (0.55 down) to its tip (a sixth of the frame above).
    std::vector<int> grid;
    for (int row = 0; row < 8; row++) {
        for (int column = 0; column < 8; column++) {
            const float up = (static_cast<float>(row) + 0.5f) / 8.0f;
            const float x = static_cast<float>(width) / 2.0f + (static_cast<float>(column) - 3.5f) / 4.0f * 32.0f * 3.0f / z;
            const float y = (0.55f - up * (1.0f / z) * 0.5f) * static_cast<float>(height);
            // Held on the frame, wherever the flame stands (behind the eye, say).
            grid.push_back(at(static_cast<std::uint32_t>(std::clamp(x, 0.0f, static_cast<float>(width - 1))),
                              static_cast<std::uint32_t>(std::clamp(y, 0.0f, static_cast<float>(height - 1)))));
        }
    }
    return {at(width / 2, flame_y), at(width / 2 + 60, flame_y), around, around_blue, grid};
}

} // namespace

int main() {
    const Seen alone = FireSeen({});
    std::printf("a flame over black: in it %d, beside it %d\n", alone.flame, alone.beside);
    Check("a flame adds light where it stands", alone.flame > 60);
    Check("and none beside it", alone.beside == 0);
    Check("its heart passes white, for bloom", alone.flame >= 200);

    const Seen wall_only = FireSeen({.wall_at = 2.0f, .fog = 0.0f});
    const Seen hidden = FireSeen({.wall_at = 2.0f});
    const Seen behind_wall = FireSeen({.wall_at = 5.0f});
    const Seen far_wall_only = FireSeen({.wall_at = 5.0f, .fog = 0.0f});
    std::printf("a wall nearer: %d (the wall alone %d); a wall beyond: %d (the wall alone %d)\n", hidden.flame, wall_only.flame, behind_wall.flame, far_wall_only.flame);
    Check("what stands nearer the eye hides it", hidden.flame == wall_only.flame);
    Check("what stands beyond it doesn't", behind_wall.flame > far_wall_only.flame + 40);

    Check("all fog leaves nothing of it", FireSeen({.fog = 0.0f}).flame == 0);
    Check("once the frame's light has ended it isn't drawn", FireSeen({.after_finish = true}).flame == 0);
    Check("behind the eye it isn't drawn", FireSeen({.fire_at = -3.0f}).flame == 0);
    // Nearer than its own height it fades rather than going out (here at 0.6 of it, half its light or so).
    const int near = FireSeen({.fire_at = 0.6f}).flame;
    std::printf("a flame nearer than its height: %d\n", near);
    Check("nearer the eye than its height it fades, not out at once", near > 20);

    // Burning calmly (a candle's): a steady teardrop, whole where a torch's is torn, so it fills its middle and still adds nothing beside it.
    const Seen calm = FireSeen({.calm = 1.0f});
    std::printf("a calm flame: in it %d, beside it %d\n", calm.flame, calm.beside);
    Check("a calm flame adds light where it stands, and none beside it", calm.flame > 60 && calm.beside == 0);
    // A fire of another colour burns in it: a violet one bluer than red, where fire's own is redder than blue.
    const Seen violet = FireSeen({.hue = {0.6f, 0.3f, 1.0f, 1.0f}});
    Check("a fire's own colours are fire's", alone.around > alone.around_blue * 2);
    Check("a hued fire burns in its hue", violet.around_blue > violet.around && violet.beside == 0);
    // One flame a tenth of a second apart: a torch's torn edge and tongues have risen and changed, a calm flame's barely.
    const auto apart = [](const Seen &a, const Seen &b) {
        long differ = 0;
        for (std::size_t i = 0; i < a.grid.size() && i < b.grid.size(); i++) {
            differ += std::abs(a.grid[i] - b.grid[i]);
        }
        return differ;
    };
    const long torches = apart(FireSeen({}), FireSeen({.ticks = 7}));
    const long candles = apart(FireSeen({.calm = 1.0f}), FireSeen({.calm = 1.0f, .ticks = 7}));
    std::printf("a flame a tenth of a second apart differs: a torch's %ld, a calm one's %ld\n", torches, candles);
    Check("a calm flame is steady where a torch's is torn", candles * 3 < torches);

    // Glowing from its own shape (Fire::glow): bloom spreads its glow round about, past its width, more than its light past white alone.
    const Seen unglowing = FireSeen({.bloom = 1.0f});
    const Seen glowing = FireSeen({.bloom = 1.0f, .glow = 4.0f});
    std::printf("bloomed: beside a flame %d, beside a glowing one %d\n", unglowing.beside, glowing.beside);
    Check("a glowing flame glows round about", glowing.beside > unglowing.beside + 4);
    Check("without bloom its glow isn't seen", FireSeen({.glow = 4.0f}).beside == 0);
    // A far flame, a pixel or so wide: its glow gives about the same light wherever it falls on the pixels.
    long least = 1L << 40;
    long most = 0;
    for (const float moved : {0.0f, 0.5f, 1.0f, 1.5f}) {
        const Seen far = FireSeen({.bloom = 1.0f, .glow = 40.0f, .size = 0.03f, .moved = moved});
        std::printf("a far glowing flame moved %.1f pixels: its light %ld\n", moved, far.around);
        least = std::min(least, far.around);
        most = std::max(most, far.around);
    }
    Check("a far flame's glow gives about the same light wherever it falls", least > 0 && static_cast<double>(most) <= 1.25 * static_cast<double>(least));

    std::printf("%s\n", g_failures == 0 ? "all passed" : "FAILURES");
    return g_failures == 0 ? 0 : 1;
}
