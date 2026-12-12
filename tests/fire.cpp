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
    int  copied_flame = 0; // 200 pixels to its right, where a copy of the screen laid there shows it
    int  grey = 0;         // in the grey square blitted onto the screen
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
    bool  cupped = false;       // it burns down in a cup (Fire::cupped)
    bool  among_effects = false; // given between two of the game's own additive effects, in the top left corner, which hold the screen in its encoding
    bool  copied = false;        // and the screen then copied, the copy laid over the frame 200 pixels to the right (Seen::copied_flame)
    bool  faded = false;         // and the whole frame then covered in black, as a fade to black covers it
    bool  blitted = false;       // with copied: the screen copied by a blit into a plain texture, not grabbed into a surface
    bool  grey_square = false;   // and then a mid-grey texture blitted onto the screen, at 400 to 464 across, 100 to 164 down (Seen::grey)
    bool  attract = false;       // given in the attract movie's one pass for the whole frame, after the shadow volumes' darkening over the whole window
};

// One of the game's own effects: a dim additive square in the frame's top left corner, away from the flame.
void CornerEffect(noktus::Renderer &renderer) {
    const noktus::Color                   dim = {0.2f, 0.2f, 0.2f, 1.0f};
    const std::array<noktus::Vertex2D, 4> corner = {noktus::Vertex2D{.x = 0, .y = 0, .color = dim}, noktus::Vertex2D{.x = 40, .y = 0, .color = dim},
                                                    noktus::Vertex2D{.x = 40, .y = 40, .color = dim}, noktus::Vertex2D{.x = 0, .y = 40, .color = dim}};
    noktus::Draw2D effect;
    effect.vertices = corner;
    effect.layer = noktus::Layer2D::World;
    effect.material.blend = noktus::Blend::Additive;
    effect.material.lit = false;
    effect.material.fogged = false;
    effect.material.depth_test = noktus::DepthTest::Always;
    effect.material.depth_write = false;
    renderer.Draw(effect);
}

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
    renderer->SetPass(asked.attract ? noktus::Pass::Attract : noktus::Pass::Effects);
    if (asked.attract) {
        // Darkening where a shadow volume marked (nothing is, here), over the whole window, as the game's shadows darken.
        const noktus::Color                   shade = {0, 0, 0, 0.5f};
        const std::array<noktus::Vertex2D, 4> whole = {noktus::Vertex2D{.x = 0, .y = 0, .color = shade}, noktus::Vertex2D{.x = 640, .y = 0, .color = shade},
                                                       noktus::Vertex2D{.x = 640, .y = 480, .color = shade}, noktus::Vertex2D{.x = 0, .y = 480, .color = shade}};
        noktus::Draw2D darken;
        darken.vertices = whole;
        darken.layer = noktus::Layer2D::Window;
        darken.material.blend = noktus::Blend::Darken;
        darken.material.shadow_volume = noktus::ShadowVolume::InShadow;
        darken.material.lit = false;
        darken.material.fogged = false;
        darken.material.depth_test = noktus::DepthTest::Always;
        darken.material.depth_write = false;
        renderer->Draw(darken);
    }
    if (asked.among_effects) {
        CornerEffect(*renderer);
    }
    const float z = asked.fire_at;
    // Eye x over z is the frame's -1 to 1 across its 640 pixels.
    renderer->AddFire({.key = static_cast<noktus::ObjectKey>(asked.key), .position = {asked.moved / 320.0f * z, 0.1f * z, z}, .height = asked.size,
                       .width = 0.6f * asked.size, .light = {3.0f, 3.0f, 3.0f, 1.0f}, .fog = asked.fog, .glow = asked.glow, .calm = asked.calm, .hue = asked.hue, .cupped = asked.cupped});
    if (asked.among_effects) {
        CornerEffect(*renderer);
    }
    if (asked.grey_square) {
        const noktus::TextureId         grey = renderer->CreateTexture({.name = "grey", .width = 64, .height = 64, .has_alpha = false});
        const std::vector<std::uint8_t> texels(static_cast<std::size_t>(64) * 64 * 4, 128);
        renderer->UpdateTexture(grey, 0, {0, 0, 64, 64}, texels);
        renderer->Blit(grey, {0, 0, 64, 64}, noktus::TextureId::None, {400, 100, 64, 64}, noktus::Filter::Nearest);
    }
    if (asked.faded) {
        const noktus::Color                   black = {0, 0, 0, 1};
        const std::array<noktus::Vertex2D, 4> whole = {noktus::Vertex2D{.x = 0, .y = 0, .color = black}, noktus::Vertex2D{.x = 640, .y = 0, .color = black},
                                                       noktus::Vertex2D{.x = 640, .y = 480, .color = black}, noktus::Vertex2D{.x = 0, .y = 480, .color = black}};
        noktus::Draw2D fade;
        fade.vertices = whole;
        fade.layer = noktus::Layer2D::World;
        fade.material.blend = noktus::Blend::Alpha;
        fade.material.lit = false;
        fade.material.fogged = false;
        fade.material.depth_test = noktus::DepthTest::Always;
        fade.material.depth_write = false;
        renderer->Draw(fade);
    }
    if (asked.copied) {
        const noktus::SurfaceId copy = renderer->Surface({.width = 640, .height = 480, .has_alpha = false});
        const noktus::TextureId plain = renderer->CreateTexture({.name = "copy", .width = 640, .height = 480, .has_alpha = false});
        if (asked.blitted) {
            renderer->Blit(noktus::TextureId::None, {0, 0, 640, 480}, plain, {0, 0, 640, 480}, noktus::Filter::Nearest);
        } else {
            renderer->GrabScreen(copy);
        }
        const noktus::Color                   white = {1, 1, 1, 1};
        const std::array<noktus::Vertex2D, 4> whole = {noktus::Vertex2D{.x = 200, .y = 0, .u = 0, .v = 0, .color = white}, noktus::Vertex2D{.x = 840, .y = 0, .u = 640, .v = 0, .color = white},
                                                       noktus::Vertex2D{.x = 840, .y = 480, .u = 640, .v = 480, .color = white}, noktus::Vertex2D{.x = 200, .y = 480, .u = 0, .v = 480, .color = white}};
        noktus::Draw2D laid;
        laid.vertices = whole;
        laid.layer = noktus::Layer2D::World;
        laid.material.albedo = asked.blitted ? plain : renderer->SurfaceTexture(copy);
        laid.material.filter = noktus::Filter::Nearest;
        laid.material.black_is_clear = false;
        laid.material.lit = false;
        laid.material.fogged = false;
        laid.material.depth_test = noktus::DepthTest::Always;
        laid.material.depth_write = false;
        renderer->Draw(laid);
    }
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
    return {at(width / 2, flame_y), at(width / 2 + 60, flame_y), around, around_blue, grid, at(width / 2 + 200, flame_y), at(432 * width / 640, 132 * height / 480)};
}

} // namespace

int main() {
    const Seen alone = FireSeen({});
    std::printf("a flame over black: in it %d, beside it %d\n", alone.flame, alone.beside);
    Check("a flame adds light where it stands", alone.flame > 60);
    Check("and none beside it", alone.beside == 0);
    Check("its heart passes white, for bloom", alone.flame >= 200);
    // Given among the game's own effects, which hold the screen in its encoding, it waits for the screen to hold light (the scene's finish here) and
    // comes out as given alone; with its glow too.
    {
        const Seen among = FireSeen({.among_effects = true});
        int        apart = 0;
        for (std::size_t i = 0; i < among.grid.size(); i++) {
            apart = std::max(apart, std::abs(among.grid[i] - alone.grid[i]));
        }
        const Seen glowing_alone = FireSeen({.bloom = 1.0f, .glow = 4.0f});
        const Seen glowing_among = FireSeen({.bloom = 1.0f, .glow = 4.0f, .among_effects = true});
        std::printf("among the game's effects: %d levels apart in its flame at most; its glow around %ld, alone %ld\n", apart, glowing_among.around, glowing_alone.around);
        Check("a flame among the game's effects is drawn as one alone", apart <= 2 && among.flame > 60);
        Check("and its glow too", std::abs(glowing_among.around - glowing_alone.around) <= glowing_alone.around / 50);
        // A copy of the screen taken after it, while it would wait, has it: it's drawn before anything reads the screen.
        const Seen copied = FireSeen({.among_effects = true, .copied = true});
        std::printf("a copy of the screen taken after it, laid 200 pixels to its right: there %d, the flame itself %d\n", copied.copied_flame, alone.flame);
        Check("a copy of the screen taken after it has it", copied.copied_flame > 60 && std::abs(copied.copied_flame - alone.flame) <= 12);
        // And one blitted into a plain texture, which holds only the display's encoding, whatever the screen held when the copy was asked for.
        const Seen blitted = FireSeen({.among_effects = true, .copied = true, .blitted = true});
        std::printf("a copy blitted into a plain texture after it, laid 200 pixels to its right: there %d, the flame itself %d\n", blitted.copied_flame, alone.flame);
        Check("a copy blitted into a plain texture after it has it as it is", std::abs(blitted.copied_flame - copied.copied_flame) <= 8);
        // A picture blitted onto the screen after it keeps its colour, as it does with nothing waiting.
        const int grey_among = FireSeen({.among_effects = true, .grey_square = true}).grey;
        const int grey_alone = FireSeen({.grey_square = true}).grey;
        std::printf("a grey picture blitted onto the screen after it: %d, with no flame waiting %d\n", grey_among, grey_alone);
        Check("a picture blitted onto the screen after it keeps its colour", grey_alone > 60 && std::abs(grey_among - grey_alone) <= 2);
        // What covers the frame after it (a fade to black) covers it, though nothing of the fade's is deep.
        const Seen faded = FireSeen({.among_effects = true, .faded = true});
        std::printf("faded to black after it: in it %d\n", faded.flame);
        Check("a fade after it covers it", faded.flame <= 2);
    }

    const Seen wall_only = FireSeen({.wall_at = 2.0f, .fog = 0.0f});
    const Seen hidden = FireSeen({.wall_at = 2.0f});
    const Seen behind_wall = FireSeen({.wall_at = 5.0f});
    const Seen far_wall_only = FireSeen({.wall_at = 5.0f, .fog = 0.0f});
    std::printf("a wall nearer: %d (the wall alone %d); a wall beyond: %d (the wall alone %d)\n", hidden.flame, wall_only.flame, behind_wall.flame, far_wall_only.flame);
    Check("what stands nearer the eye hides it", hidden.flame == wall_only.flame);
    Check("what stands beyond it doesn't", behind_wall.flame > far_wall_only.flame + 40);

    // A wall a quarter of its width in front of its foot (half its half width): one burning in a cup is hidden there, as a sconce's bowl hides what
    // burns inside it, and seen higher up; one not (a torch's, wrapping its head) is seen all the way up, as before.
    {
        const float  wall = 3.0f - 0.15f;
        const Seen   wall_alone = FireSeen({.wall_at = wall, .fog = 0.0f});
        const Seen   cupped = FireSeen({.wall_at = wall, .cupped = true});
        const Seen   open = FireSeen({.wall_at = wall});
        const auto   foot = [](const Seen &seen) { return std::max(seen.grid[3], seen.grid[4]); };          // its lowest row, in its middle
        const auto   upper = [](const Seen &seen) { return std::max(seen.grid[5 * 8 + 3], seen.grid[5 * 8 + 4]); }; // two thirds up
        std::printf("a wall just in front of its foot: in a cup, its foot %d and above %d; not, its foot %d (the wall alone %d, %d)\n", foot(cupped),
                    upper(cupped), foot(open), foot(wall_alone), upper(wall_alone));
        Check("in a cup, what's just in front of its foot hides it there", foot(cupped) == foot(wall_alone));
        Check("but not higher up", upper(cupped) > upper(wall_alone) + 20);
        Check("not in a cup, it stands in front of what's at its foot", foot(open) > foot(wall_alone) + 20);
    }

    Check("all fog leaves nothing of it", FireSeen({.fog = 0.0f}).flame == 0);
    Check("once the frame's light has ended it isn't drawn", FireSeen({.after_finish = true}).flame == 0);
    // The attract movie's frame is one pass: its shadows' darkening, over the whole window, is still the scene's, and leaves the light for the fires after.
    const Seen attract = FireSeen({.attract = true});
    std::printf("in the attract movie after its shadows' darkening: in it %d\n", attract.flame);
    Check("in the attract movie, after the shadows' darkening, it's drawn", std::abs(attract.flame - alone.flame) <= 2);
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
