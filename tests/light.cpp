#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "test_window.hpp"

// Light on a lit mesh, worked out for each pixel: across a face as well as at its corners; on a solid mesh with the linear scene, in linear light, as modern
// games light, and past the game's clamps; never NaN where a face's corners turn opposite ways.
namespace {

constexpr noktus::Mat4 kIdentity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

int g_failures = 0;

void Check(const char *what, bool passed) {
    std::printf("%s %s\n", passed ? "ok    " : "FAILED", what);
    g_failures += passed ? 0 : 1;
}

struct Lit {
    float          light = 1.0f;   // the light's colour, grey, shining straight at the quad
    float          ambient = 0.0f; // the ambient, grey
    noktus::Vec3   left_normal = {0, 0, -1};
    noktus::Vec3   right_normal = {0, 0, -1};
    float          opacity = 1.0f; // less than 1: a see-through mesh, which blends
    noktus::Vec3   light_direction = {0, 0, 1}; // where the light shines: down the view unless asked
    float          second_light = 0.0f; // a second light, grey, shining as the first
    noktus::Vec3   up = {0, 0, 0};      // the scene's up (SceneLight), none unless asked
    float          ground = 1.0f;       // the scene's ambient from below, as a share of that from above
};

// A white quad over the whole frame, its left corners turned one way and its right another, lit by one light. Returns the red
// level at the middle and at the left edge, along the middle row.
std::array<int, 2> Draw(bool linear, const Lit &lit) {
    TestWindow         window(640, 480);
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    host.linear = linear;
    auto renderer = noktus::CreateVulkanRenderer(host);
    renderer->SetCamera({kIdentity, kIdentity});
    renderer->SetSceneLight({.up = lit.up, .ground = lit.ground});
    const noktus::TextureId           white = renderer->CreateTexture({.name = "white", .width = 1, .height = 1, .has_alpha = false});
    const std::array<std::uint8_t, 4> texel = {255, 255, 255, 255};
    renderer->UpdateTexture(white, 0, {0, 0, 1, 1}, texel);

    // Vertex colours run to 2, as the game's do: 1 is the art's own brightness.
    const noktus::Color                    colour = {1, 1, 1, 1};
    const std::array<noktus::Vertex3D, 4>  quad = {noktus::Vertex3D{.position = {-1, -1, 0.5f}, .normal = lit.left_normal, .u = 0, .v = 0, .color = colour},
                                                   noktus::Vertex3D{.position = {1, -1, 0.5f}, .normal = lit.right_normal, .u = 1, .v = 0, .color = colour},
                                                   noktus::Vertex3D{.position = {1, 1, 0.5f}, .normal = lit.right_normal, .u = 1, .v = 1, .color = colour},
                                                   noktus::Vertex3D{.position = {-1, 1, 0.5f}, .normal = lit.left_normal, .u = 0, .v = 1, .color = colour}};
    constexpr std::array<std::uint32_t, 6> indices = {0, 1, 2, 0, 2, 3};
    noktus::MeshDraw                       draw;
    draw.transform = draw.local = draw.projection = kIdentity;
    draw.material.albedo = white;
    draw.material.filter = noktus::Filter::Nearest;
    draw.material.lit = true;
    draw.material.fogged = false;
    draw.material.tint = {1, 1, 1, 1};
    draw.material.depth_test = noktus::DepthTest::NearerOrEqual; // tested against depth, as a wall is: what ignores depth is the screen's
    draw.material.depth_write = lit.opacity >= 1.0f;
    draw.material.blend = lit.opacity >= 1.0f ? noktus::Blend::Opaque : noktus::Blend::Alpha;
    draw.ambient_tint = {1, 1, 1, 1};
    draw.opacity = lit.opacity;
    draw.vertex_colors = true;
    draw.index_count = 6;
    draw.lighting.ambient = {lit.ambient, lit.ambient, lit.ambient, 1};
    draw.lighting.light_count = lit.second_light > 0.0f ? 2 : 1;
    draw.lighting.lights[0].direction = lit.light_direction;
    draw.lighting.lights[0].color = {lit.light, lit.light, lit.light, 1};
    draw.lighting.lights[1].direction = lit.light_direction;
    draw.lighting.lights[1].color = {lit.second_light, lit.second_light, lit.second_light, 1};

    renderer->BeginTick();
    renderer->SetPass(noktus::Pass::Ground);
    renderer->Draw(quad, indices, draw);
    renderer->EndTick();
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(*renderer, &width, &height);
    const auto at = [&](std::uint32_t x) { return static_cast<int>(pixels[(static_cast<std::size_t>(height / 2) * width + x) * 4]); };
    const std::array<int, 2> seen = {at(width / 2), at(4)};
    renderer->DestroyTexture(white);
    return seen;
}

} // namespace

int main() {
    // Past the art's own brightness, on a solid mesh with the linear scene: more light is brighter, the tone map easing it, where the game clipped at white.
    const int art = Draw(true, {.light = 1.0f})[0];
    const int past = Draw(true, {.light = 1.2f})[0];
    std::printf("solid, linear: light 1 gives %d, light 1.2 gives %d\n", art, past);
    Check("light past the art's brightness isn't clipped on a solid mesh", past >= art + 4);

    // What blends keeps the game's clamp: the same two lights give the same.
    const int blended_art = Draw(true, {.light = 1.0f, .opacity = 0.99f})[0];
    const int blended_past = Draw(true, {.light = 1.2f, .opacity = 0.99f})[0];
    std::printf("see-through, linear: light 1 gives %d, light 1.2 gives %d\n", blended_art, blended_past);
    Check("what blends keeps the game's clamp", std::abs(blended_past - blended_art) <= 1);

    // With linear off, as the game drew it: clipped at white.
    const int off_art = Draw(false, {.light = 1.0f})[0];
    const int off_past = Draw(false, {.light = 1.2f})[0];
    std::printf("linear off: light 1 gives %d, light 1.2 gives %d\n", off_art, off_past);
    Check("with linear off, light past the art is clipped as the game's was", off_art >= 254 && off_past >= 254);

    // Light as modern games light (the owner's direction of 2026-11-13): a surface facing its light squarely, the ambient with it, is as bright as the game
    // made it, the light's intensity calibrated so...
    const int game_full = Draw(true, {.light = 1.0f})[0];
    const int squarely = Draw(true, {.light = 0.5f, .ambient = 0.5f})[0];
    std::printf("facing squarely: ambient and light half each %d, the game's full light %d\n", squarely, game_full);
    Check("a surface facing its light squarely is as bright as the game made it", std::abs(squarely - game_full) <= 1);
    // ...and from there light falls off with the cosine in light: at 60 degrees, half the light (188 levels once encoded), where the game halved it in the
    // encoding (128).
    const noktus::Vec3 sixty = {0.8660254f, 0, -0.5f};
    const int          linear_half = Draw(true, {.light = 1.0f, .left_normal = sixty, .right_normal = sixty})[0];
    const int          game_half = Draw(false, {.light = 1.0f, .left_normal = sixty, .right_normal = sixty})[0];
    std::printf("lit at 60 degrees: in light %d, as the game had it %d\n", linear_half, game_half);
    Check("light falls off with the angle in light", std::abs(linear_half - 188) <= 2 && std::abs(game_half - 128) <= 1);

    // Two lights add as light does: two halves give each half's light, together, short of one light at full (241).
    const int two_halves = Draw(true, {.light = 0.5f, .second_light = 0.5f})[0];
    std::printf("two lights at half each: %d, one at full %d\n", two_halves, game_full);
    Check("lights add as light does", std::abs(two_halves - 176) <= 2);

    // A see-through mesh beside a solid one, under the same light, is lit alike (a trunk and its leaves), keeping the game's clamp at white.
    const int see_through_half = Draw(true, {.light = 1.0f, .left_normal = sixty, .right_normal = sixty, .opacity = 0.99f})[0];
    std::printf("lit at 60 degrees, see-through: %d, solid %d\n", see_through_half, linear_half);
    Check("what blends is lit in light as what's solid is", std::abs(see_through_half - linear_half) <= 3);

    // The ambient comes more from above than below (SceneLight, ground half the sky): a surface facing up gets 4/3 of it, one facing sideways the ambient
    // itself, one facing down 2/3. Up is towards the camera here, the quad facing it. Ambient 0.5 alone: 128 as the game drew it.
    const int facing_up = Draw(true, {.light = 0.0f, .ambient = 0.5f, .up = {0, 0, -1}, .ground = 0.5f})[0];
    const int sideways = Draw(true, {.light = 0.0f, .ambient = 0.5f, .up = {0, 1, 0}, .ground = 0.5f})[0];
    const int facing_down = Draw(true, {.light = 0.0f, .ambient = 0.5f, .up = {0, 0, 1}, .ground = 0.5f})[0];
    std::printf("ambient from above and below: facing up %d, sideways %d, facing down %d\n", facing_up, sideways, facing_down);
    Check("the ambient comes more from above than below, a wall getting the ambient", std::abs(facing_up - 147) <= 2 && std::abs(sideways - 128) <= 1 &&
                                                                                      std::abs(facing_down - 107) <= 2);

    // Corners turned apart, each 0.8 towards the light: lit at its corners alone, the face would be 0.8 throughout; lit for each pixel, it's 1 in the middle,
    // where the normal between them faces the light squarely.
    const std::array<int, 2> across = Draw(false, {.light = 1.0f, .left_normal = {-0.6f, 0, -0.8f}, .right_normal = {0.6f, 0, -0.8f}});
    std::printf("across a face: middle %d, edge %d\n", across[0], across[1]);
    Check("light is worked out across a face, not only at its corners", across[0] >= 250 && across[1] < across[0] - 20);

    // Corners turned opposite ways, so that the normal passes through nothing at the middle pixel's centre (320.5 of 640 across): there, the ambient alone
    // (a quarter: 64 levels). The light shines across, so a normal there that missed nothing by a little would face it or face away, never give 64.
    // Normalising nothing is NaN, and what max() makes of NaN is the GPU's choice: the RTX 3070 makes it 0, so there this proves the guard's answer, not that
    // without it the pixel would have been NaN.
    const float              across_light = 1.0f / std::sqrt(2.0f);
    const std::array<int, 2> opposite = Draw(false, {.light = 1.0f, .ambient = 0.25f, .left_normal = {320.5f / 640.0f, 0, 0}, .right_normal = {-319.5f / 640.0f, 0, 0},
                                                     .light_direction = {-across_light, 0, across_light}});
    std::printf("corners turned opposite ways: middle %d\n", opposite[0]);
    Check("where the normal passes through nothing, the ambient alone", std::abs(opposite[0] - 64) <= 2);

    std::printf("%s\n", g_failures == 0 ? "all passed" : "FAILURES");
    return g_failures == 0 ? 0 : 1;
}
