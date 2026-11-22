#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "test_window.hpp"

// Bloom and light of a surface's own (VulkanHost::bloom, Material::emissive): with the linear scene, light past white spreads around what gives it, and
// nothing the art draws as white or less does.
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
    int square = 0; // its middle
    int beside = 0; // 16 pixels clear of its left edge
    int corner = 0; // the frame's top left
    long around = 0; // all the light within 40 pixels of the middle, but the middle 24 by 24, where the tone map eases it
};

// A small solid square in the middle of a black frame, 64 by 48 pixels unless asked (wide and high, and moved right, in pixels): of a colour (vertex
// colours run to 2, as the game's do: 1 is half), with light of its own. Beside is measured 16 pixels clear of the 64-pixel square's left edge.
Seen Square(bool linear, float bloom, float grey, float emissive, float pixels_wide = 64.0f, float pixels_high = 48.0f, float moved = 0.0f, bool effect_first = false,
            bool switched = false) {
    TestWindow         window(640, 480);
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    host.linear = linear;
    host.bloom = switched ? (bloom > 0.0f ? 0.0f : 1.0f) : bloom; // switched: begun the other way, drawn and read once, then set while running
    auto renderer = noktus::CreateVulkanRenderer(host);
    renderer->SetCamera({kIdentity, kPerspective});
    const noktus::Color                    colour = {grey, grey, grey, 1};
    const float                            z = 2.0f;
    // Eye x over z is the frame's -1 to 1 across its 640 pixels, and y its 480.
    const float                            left = (moved - pixels_wide / 2.0f) / 320.0f * z;
    const float                            right = (moved + pixels_wide / 2.0f) / 320.0f * z;
    const float                            half_high = pixels_high / 480.0f * z;
    const std::array<noktus::Vertex3D, 4>  square = {noktus::Vertex3D{.position = {left, -half_high, z}, .color = colour}, noktus::Vertex3D{.position = {right, -half_high, z}, .color = colour},
                                                     noktus::Vertex3D{.position = {right, half_high, z}, .color = colour}, noktus::Vertex3D{.position = {left, half_high, z}, .color = colour}};
    constexpr std::array<std::uint32_t, 6> indices = {0, 1, 2, 0, 2, 3};
    noktus::MeshDraw                       draw;
    draw.transform = draw.local = draw.projection = kIdentity;
    draw.material.lit = false;
    draw.material.fogged = false;
    draw.material.depth_test = noktus::DepthTest::NearerOrEqual;
    draw.material.emissive = {emissive, emissive, emissive, 1};
    draw.vertex_colors = true;
    draw.index_count = 6;
    const auto play = [&] {
        renderer->BeginTick();
        if (effect_first) {
            // An effect adding nothing, over the whole frame, in the sky (a pass before the ground's: within a pass, what's opaque draws first): the screen
            // goes to the game's encoding for it, and the square draws onto that.
            const std::array<noktus::Vertex2D, 4> cover = {noktus::Vertex2D{.x = 0, .y = 0, .depth = 1, .color = {0, 0, 0, 1}}, noktus::Vertex2D{.x = 640, .y = 0, .depth = 1, .color = {0, 0, 0, 1}},
                                                           noktus::Vertex2D{.x = 640, .y = 480, .depth = 1, .color = {0, 0, 0, 1}}, noktus::Vertex2D{.x = 0, .y = 480, .depth = 1, .color = {0, 0, 0, 1}}};
            noktus::Draw2D effect;
            effect.layer = noktus::Layer2D::World;
            effect.vertices = cover;
            effect.material.blend = noktus::Blend::Additive;
            effect.material.fogged = false;
            effect.material.lit = false;
            effect.material.depth_test = noktus::DepthTest::NearerOrEqual;
            effect.material.depth_write = false;
            renderer->SetPass(noktus::Pass::Sky);
            renderer->Draw(effect);
        }
        renderer->SetPass(noktus::Pass::Ground);
        renderer->Draw(square, indices, draw);
        renderer->EndTick();
    };
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    if (switched) {
        play();
        noktus::ReadScreen(*renderer, &width, &height);
        noktus::SetBloom(*renderer, bloom);
    }
    play();
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(*renderer, &width, &height);
    const auto at = [&](std::uint32_t x, std::uint32_t y) { return static_cast<int>(pixels[(static_cast<std::size_t>(y) * width + x) * 4]); };
    long around = 0;
    for (std::uint32_t y = height / 2 - 40; y < height / 2 + 40; y++) {
        for (std::uint32_t x = width / 2 - 40; x < width / 2 + 40; x++) {
            const bool middle = x + 12 >= width / 2 && x < width / 2 + 12 && y + 12 >= height / 2 && y < height / 2 + 12;
            around += middle ? 0 : at(x, y);
        }
    }
    return {at(width / 2, height / 2), at(width / 2 - 32 - 16, height / 2), at(2, 2), around};
}

// A glow at eye depth 3 in the middle of a black frame, its radius a tenth of a unit (about 11 pixels) unless asked, moved right and down by the pixels
// asked, with a grey wall square across the middle at the depth asked (0 for none). Seen: the middle, and 24 pixels beside it, past the glow's own
// edge, where only bloom reaches; around, all the light within 40 pixels of the middle.
Seen GlowSeen(float bloom, float wall_at, float seen_through = 0.0f, bool after_finish = false, float size = 0.1f, float brightness = 8.0f,
              float moved = 0.0f) {
    TestWindow         window(640, 480);
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    host.linear = true;
    host.bloom = bloom;
    auto renderer = noktus::CreateVulkanRenderer(host);
    renderer->SetCamera({kIdentity, kPerspective});
    renderer->BeginTick();
    if (wall_at > 0.0f) {
        const noktus::Color                    colour = {0.4f, 0.4f, 0.4f, 1};
        const float                            z = wall_at;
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
    if (after_finish) {
        renderer->EndLinearLight();
    }
    // Eye x over z is the frame's -1 to 1 across its 640 pixels; y likewise, as the frame's camera has it.
    const float shift = moved / 320.0f * 3.0f;
    renderer->AddGlow({.position = {shift, shift, 3.0f}, .color = {brightness, brightness, brightness, 1.0f}, .size = size, .seen_through = seen_through});
    renderer->EndTick();
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(*renderer, &width, &height);
    const auto at = [&](std::uint32_t x, std::uint32_t y) { return static_cast<int>(pixels[(static_cast<std::size_t>(y) * width + x) * 4]); };
    long around = 0;
    for (std::uint32_t y = height / 2 - 40; y < height / 2 + 40; y++) {
        for (std::uint32_t x = width / 2 - 40; x < width / 2 + 40; x++) {
            around += at(x, y);
        }
    }
    return {at(width / 2, height / 2), at(width / 2 - 24, height / 2), at(2, 2), around};
}

} // namespace

int main() {
    const Seen white = Square(true, 1.0f, 2.0f, 0.0f);
    std::printf("white: middle %d, beside %d, corner %d\n", white.square, white.beside, white.corner);
    Check("white, as the art draws it, doesn't bloom", white.beside <= 1);

    const Seen lit = Square(true, 1.0f, 2.0f, 2.0f);
    std::printf("white giving off twice its light again: middle %d, beside %d, corner %d\n", lit.square, lit.beside, lit.corner);
    Check("light of its own past white blooms around it", lit.beside >= 8);
    Check("the bloom falls off with distance", lit.corner < lit.beside);

    // Drawn while the screen holds the game's encoding (after an effect), light of its own comes out the same.
    const Seen encoded_lit = Square(true, 1.0f, 2.0f, 2.0f, 64.0f, 48.0f, 0.0f, true);
    std::printf("the same after an effect: middle %d, beside %d\n", encoded_lit.square, encoded_lit.beside);
    Check("light of its own drawn onto the encoding comes out the same", std::abs(encoded_lit.square - lit.square) <= 1 && std::abs(encoded_lit.beside - lit.beside) <= 1);

    const Seen unbloomed = Square(true, 0.0f, 2.0f, 2.0f);
    std::printf("the same without bloom: middle %d, beside %d\n", unbloomed.square, unbloomed.beside);
    Check("without bloom, nothing spreads", unbloomed.beside <= 1);

    // Switched while running, it's as it would have been from the start.
    const Seen turned_on = Square(true, 1.0f, 2.0f, 2.0f, 64.0f, 48.0f, 0.0f, false, true);
    const Seen turned_off = Square(true, 0.0f, 2.0f, 2.0f, 64.0f, 48.0f, 0.0f, false, true);
    std::printf("bloom switched while running: on beside %d, off beside %d\n", turned_on.beside, turned_off.beside);
    Check("bloom switched while running is as from the start", std::abs(turned_on.beside - lit.beside) <= 1 && std::abs(turned_on.square - lit.square) <= 1 &&
                                                                  std::abs(turned_off.beside - unbloomed.beside) <= 1);

    // A small light's bloom stays near enough as it is as the light moves a pixel at a time. Halving the picture alone makes a two-pixel light's
    // glow differ by about a fifth as it moves across the half-size grid (19%, weighted or not); the first level's weighting by brightness must add
    // nothing to that: weighted without its weights normalised, it was 30%.
    long least = 1L << 40;
    long most = 0;
    for (const float moved : {0.0f, 1.0f, 2.0f, 3.0f}) {
        const Seen dot = Square(true, 1.0f, 2.0f, 8.0f, 2.0f, 2.0f, moved);
        std::printf("a two-pixel light moved %.0f: its glow %ld\n", moved, dot.around);
        least = std::min(least, dot.around);
        most = std::max(most, dot.around);
    }
    Check("a small light's bloom stays steady as it moves", least > 0 && most - least <= most / 4);

    // A grey surface giving off light is brighter by it, and the tone map eases it short of white.
    const Seen grey = Square(true, 0.0f, 1.0f, 0.0f);
    const Seen glowing = Square(true, 0.0f, 1.0f, 1.0f);
    std::printf("grey %d, giving off as much again %d\n", grey.square, glowing.square);
    Check("light of its own brightens a surface", glowing.square > grey.square + 20);

    // Light of its own is the linear scene's: in the display's encoding, the art is drawn as it was.
    const Seen encoded = Square(false, 1.0f, 1.0f, 0.0f);
    const Seen encoded_glowing = Square(false, 1.0f, 1.0f, 1.0f);
    std::printf("without linear light: grey %d, giving off light %d, beside %d\n", encoded.square, encoded_glowing.square, encoded_glowing.beside);
    Check("without linear light, light of its own changes nothing", encoded.square == encoded_glowing.square && encoded_glowing.beside <= 1);

    // A glow (Glow): its heart past white, spread round by bloom; hidden by what stands in front of it, not by what's behind.
    const Seen glow = GlowSeen(1.0f, 0.0f);
    const Seen behind = GlowSeen(1.0f, 5.0f);
    const Seen wall = GlowSeen(1.0f, 0.0f + 2.0f);
    const Seen unbloomed_glow = GlowSeen(0.0f, 0.0f);
    std::printf("a glow: middle %d, beside %d; before a wall %d, %d; behind one %d, %d; without bloom %d\n", glow.square, glow.beside, behind.square,
                behind.beside, wall.square, wall.beside, unbloomed_glow.square);
    Check("a glow brightens its place and blooms round it", glow.square >= 64 && glow.beside >= 4);
    Check("a glow before a wall shows over it", behind.square >= glow.square - 2 && behind.beside >= glow.beside - 2);
    const Seen plain_wall = Square(true, 0.0f, 0.4f, 0.0f, 640.0f, 480.0f);
    Check("a wall in front hides it", std::abs(wall.square - plain_wall.square) <= 2 && std::abs(wall.beside - plain_wall.square) <= 2);
    Check("without bloom there's no glow", unbloomed_glow.square <= 1);
    // A lamp's glass a unit in front of its glow doesn't hide it, where the glow is seen through more than that.
    const Seen through = GlowSeen(1.0f, 2.0f, 1.5f);
    std::printf("a glow seen through a wall a unit in front: middle %d, beside %d\n", through.square, through.beside);
    Check("what it's seen through doesn't hide it", through.square >= glow.square - 2 && through.beside >= glow.beside - 2);

    // A far glow, drawn at its least (about a pixel and a half of bloom's first level in radius), gives about the same light wherever it falls on the
    // pixels: its glare's heart is never narrower than a pixel. With a heart a sixth of its radius however small, it brightened and dimmed three times
    // over as it moved.
    {
        long least_glow = 1L << 40;
        long most_glow = 0;
        for (const float moved : {0.0f, 0.5f, 1.0f, 1.5f}) {
            const Seen far = GlowSeen(1.0f, 0.0f, 0.0f, false, 0.03f, 400.0f, moved);
            std::printf("a far glow moved %.1f pixels: its light %ld\n", moved, far.around);
            least_glow = std::min(least_glow, far.around);
            most_glow = std::max(most_glow, far.around);
        }
        Check("a far glow gives about the same light wherever it falls", least_glow > 0 && static_cast<double>(most_glow) <= 1.25 * static_cast<double>(least_glow));
    }

    // Given after the scene was finished, a glow is laid on the screen, spread as bloom would have spread it, still hidden by what's in front.
    const Seen late = GlowSeen(1.0f, 0.0f, 0.0f, true);
    const Seen late_hidden = GlowSeen(1.0f, 2.0f, 0.0f, true);
    std::printf("a glow after the finish: middle %d, beside %d; behind a wall %d, %d\n", late.square, late.beside, late_hidden.square, late_hidden.beside);
    Check("a glow after the finish still shows", late.square >= 64);
    Check("a glow after the finish is hidden by what's in front", std::abs(late_hidden.square - plain_wall.square) <= 2);

    std::printf("%s\n", g_failures == 0 ? "all passed" : "FAILURES");
    return g_failures == 0 ? 0 : 1;
}
