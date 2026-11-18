#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "test_window.hpp"

// The scene in linear light (VulkanHost::linear): what blends in the world blends in linear, what's laid over it after the frame's finish blends as the
// game's art always has, and art drawn untouched comes back as it went in.
namespace {

int g_failures = 0;

void Check(const char *what, int got, int wanted, int within = 1) {
    const bool passed = std::abs(got - wanted) <= within;
    std::printf("%s %s: %d, wanted %d\n", passed ? "ok    " : "FAILED", what, got, wanted);
    g_failures += passed ? 0 : 1;
}

double Encode(double light) { return light <= 0.0031308 ? light * 12.92 : 1.055 * std::pow(light, 1.0 / 2.4) - 0.055; }
double Decode(double encoded) { return encoded <= 0.04045 ? encoded / 12.92 : std::pow((encoded + 0.055) / 1.055, 2.4); }
int    Level(double encoded) { return static_cast<int>(std::lround(encoded * 255.0)); }

// Texture coordinates are in texels: a texture's whole width is its own, here 1 for the art and 640 by 480 for surfaces and copies.
void Fill(noktus::Renderer &renderer, noktus::Pass pass, noktus::Color color, noktus::Blend blend = noktus::Blend::Opaque, noktus::TextureId texture = noktus::TextureId::None,
          noktus::Layer2D layer = noktus::Layer2D::World, float width = 640.0f, float height = 480.0f, bool tested = false, float right = 640.0f) {
    // Tested against depth, nearest, it stands among the world, as an effect does; untested, it's the screen's.
    const float                           z = tested ? 1.0f : 0.0f;
    const std::array<noktus::Vertex2D, 4> quad = {noktus::Vertex2D{.x = 0, .y = 0, .depth = z, .u = 0, .v = 0, .color = color},
                                                  noktus::Vertex2D{.x = right, .y = 0, .depth = z, .u = width, .v = 0, .color = color},
                                                  noktus::Vertex2D{.x = right, .y = 480, .depth = z, .u = width, .v = height, .color = color},
                                                  noktus::Vertex2D{.x = 0, .y = 480, .depth = z, .u = 0, .v = height, .color = color}};
    noktus::Draw2D draw;
    draw.layer = layer;
    draw.vertices = quad;
    draw.material.fogged = false;
    draw.material.lit = false;
    draw.material.depth_test = tested ? noktus::DepthTest::NearerOrEqual : noktus::DepthTest::Always;
    draw.material.depth_write = false;
    draw.material.blend = blend;
    draw.material.albedo = texture;
    draw.material.filter = noktus::Filter::Nearest;
    draw.material.black_is_clear = false;
    renderer.SetPass(pass);
    renderer.Draw(draw);
}

// The red level at the middle of the picture.
int Middle(noktus::Renderer &renderer) {
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(renderer, &width, &height);
    return pixels[(static_cast<std::size_t>(height / 2) * width + width / 2) * 4];
}

// Half-clear white over black in the world, then what the test adds.
int HalfWhite(noktus::Renderer &renderer) {
    renderer.BeginTick();
    Fill(renderer, noktus::Pass::Characters, {1, 1, 1, 0.5f}, noktus::Blend::Alpha);
    renderer.EndTick();
    return Middle(renderer);
}

void Run(bool linear, float toe) {
    TestWindow         window(640, 480);
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    host.linear = linear;
    host.tone_map_toe = toe;
    auto renderer = noktus::CreateVulkanRenderer(host);

    if (!linear) {
        Check("off: half-clear white over black mixes the encoded values", HalfWhite(*renderer), 128);
        return;
    }
    if (toe > 0.0f) {
        renderer->BeginTick();
        Fill(*renderer, noktus::Pass::Ground, {0.5f, 0.5f, 0.5f, 1});
        renderer->EndTick();
        const int got = Middle(*renderer);
        std::printf("%s with the reference's offset for darks, grey 128 comes back darker: %d\n", got < 126 ? "ok    " : "FAILED", got);
        g_failures += got < 126 ? 0 : 1;
        return;
    }
    // What the game blends draws in its own encoding, here 2D over the world ignoring depth: as it always did.
    Check("half-clear white over black, 2D over the world, gives what the art gave", HalfWhite(*renderer), 128);

    // The game's own effects draw in the display's encoding, as they were made: a glow adds what it always added.
    renderer->BeginTick();
    Fill(*renderer, noktus::Pass::Ground, {0.2f, 0.2f, 0.2f, 1});
    Fill(*renderer, noktus::Pass::Effects, {1, 1, 1, 0.25f}, noktus::Blend::Additive, noktus::TextureId::None, noktus::Layer2D::World, 640.0f, 480.0f, true);
    renderer->EndTick();
    Check("an additive glow adds what it did in the game", Middle(*renderer), Level(0.45));

    // Layers stacked past white aren't stopped there, as the game's were: the screen holds the encoding in floats, so six give more light than two,
    // which the frame's finish eases and bloom spreads (step 11: the owner's choice of 2026-11-18, that stacked effects may pass white and bloom).
    const auto stacked = [&](int layers) {
        renderer->BeginTick();
        Fill(*renderer, noktus::Pass::Ground, {0.25f, 0.25f, 0.25f, 1});
        for (int i = 0; i < layers; i++) {
            Fill(*renderer, noktus::Pass::Effects, {1, 1, 1, 0.5f}, noktus::Blend::Additive, noktus::TextureId::None, noktus::Layer2D::World, 640.0f, 480.0f, true);
        }
        renderer->EndTick();
        return Middle(*renderer);
    };
    const int two = stacked(2);
    const int six = stacked(6);
    std::printf("additive layers stacked: two %d, six %d\n", two, six);
    Check("additive layers stacked past white aren't stopped at it", six > two ? 1 : 0, 1, 0);

    // So does a see-through layer among the world.
    renderer->BeginTick();
    Fill(*renderer, noktus::Pass::Ground, {0, 0, 0, 1}, noktus::Blend::Opaque, noktus::TextureId::None, noktus::Layer2D::World, 640.0f, 480.0f, true);
    Fill(*renderer, noktus::Pass::Characters, {1, 1, 1, 0.5f}, noktus::Blend::Alpha, noktus::TextureId::None, noktus::Layer2D::World, 640.0f, 480.0f, true);
    renderer->EndTick();
    Check("a see-through layer among the world gives what the art gave", Middle(*renderer), 128);

    // The solid world drawn after an effect is back in light, and the frame's finish still gives it as drawn.
    renderer->BeginTick();
    Fill(*renderer, noktus::Pass::Effects, {0, 0, 0, 0}, noktus::Blend::Additive, noktus::TextureId::None, noktus::Layer2D::World, 640.0f, 480.0f, true);
    Fill(*renderer, noktus::Pass::Ground, {0.5f, 0.5f, 0.5f, 1}, noktus::Blend::Opaque, noktus::TextureId::None, noktus::Layer2D::World, 640.0f, 480.0f, true);
    renderer->EndTick();
    Check("the solid world after an effect comes out as drawn", Middle(*renderer), 128);

    renderer->BeginTick();
    Fill(*renderer, noktus::Pass::Ground, {0.5f, 0.5f, 0.5f, 1});
    renderer->EndTick();
    Check("grey drawn untouched comes back as it went in", Middle(*renderer), 128);

    const noktus::TextureId art = renderer->CreateTexture({.name = "linear art", .width = 1, .height = 1, .has_alpha = false});
    const std::array<std::uint8_t, 4> texel = {100, 100, 100, 255};
    renderer->UpdateTexture(art, 0, {0, 0, 1, 1}, texel);
    renderer->BeginTick();
    Fill(*renderer, noktus::Pass::Ground, {1, 1, 1, 1}, noktus::Blend::Opaque, art, noktus::Layer2D::World, 1.0f, 1.0f);
    renderer->EndTick();
    Check("a texture drawn untouched comes back as it went in", Middle(*renderer), 100);

    renderer->BeginTick();
    Fill(*renderer, noktus::Pass::Ground, {1, 1, 1, 1});
    renderer->EndTick();
    Check("white eases, as Khronos PBR Neutral takes 1 to 0.88", Middle(*renderer), Level(Encode(0.88)));

    renderer->BeginTick();
    Fill(*renderer, noktus::Pass::Effects, {0.6f, 0.6f, 0.6f, 1}, noktus::Blend::AddFixed);
    Fill(*renderer, noktus::Pass::Effects, {0.6f, 0.6f, 0.6f, 1}, noktus::Blend::AddFixed);
    renderer->EndTick();
    {
        // In the encoding 0.6 and 0.6 make 1.2, past white, which the finish eases rather than clipping.
        const int got = Middle(*renderer);
        std::printf("%s light added up past white eases, not clipped: %d\n", got > 241 && got < 255 ? "ok    " : "FAILED", got);
        g_failures += got > 241 && got < 255 ? 0 : 1;
    }

    renderer->BeginTick();
    Fill(*renderer, noktus::Pass::Ground, {0.8f, 0.8f, 0.8f, 1});
    Fill(*renderer, noktus::Pass::Fade, {0, 0, 0, 0.5f}, noktus::Blend::Alpha, noktus::TextureId::None, noktus::Layer2D::Window);
    renderer->EndTick();
    Check("a fade over the world blends as the game's art does", Middle(*renderer), Level(0.4));

    renderer->BeginTick();
    Fill(*renderer, noktus::Pass::Ground, {0.8f, 0.8f, 0.8f, 1});
    Fill(*renderer, noktus::Pass::Menu, {0, 0, 0, 0.5f}, noktus::Blend::Alpha, noktus::TextureId::None, noktus::Layer2D::Ui);
    renderer->EndTick();
    Check("the interface over the world blends as the game's art does", Middle(*renderer), Level(0.4));

    // A picture of the world taken mid-frame, drawn back: what water and depth of field do.
    const noktus::SurfaceId grab = renderer->Surface({.width = 640, .height = 480, .has_alpha = false});
    renderer->BeginTick();
    Fill(*renderer, noktus::Pass::Ground, {0.3f, 0.3f, 0.3f, 1});
    renderer->GrabScreen(grab);
    renderer->Clear({0, 0, 0, 1}, true, 0.0f, false);
    Fill(*renderer, noktus::Pass::Water, {1, 1, 1, 1}, noktus::Blend::Opaque, renderer->SurfaceTexture(grab));
    renderer->EndTick();
    Check("the world grabbed and drawn back is as it was", Middle(*renderer), Level(0.3));

    // Copied into an 8-bit texture, the world is finished first, so the copy holds what the display shows.
    const noktus::TextureId copy = renderer->CreateTexture({.name = "linear copy", .width = 640, .height = 480, .has_alpha = false});
    renderer->BeginTick();
    Fill(*renderer, noktus::Pass::Ground, {0.3f, 0.3f, 0.3f, 1});
    renderer->Blit(noktus::TextureId::None, {0, 0, 640, 480}, copy, {0, 0, 640, 480}, noktus::Filter::Nearest);
    renderer->Clear({0, 0, 0, 1}, true, 0.0f, false);
    Fill(*renderer, noktus::Pass::Menu, {1, 1, 1, 1}, noktus::Blend::Opaque, copy, noktus::Layer2D::Ui);
    renderer->EndTick();
    Check("the world copied into a texture and shown is as it was", Middle(*renderer), Level(0.3));

    // A grab taken while the world was linear, copied onto the screen after a fade has finished the frame: the finish took the grab with it.
    renderer->BeginTick();
    Fill(*renderer, noktus::Pass::Ground, {0.3f, 0.3f, 0.3f, 1});
    renderer->GrabScreen(grab);
    Fill(*renderer, noktus::Pass::Fade, {0, 0, 0, 0}, noktus::Blend::Alpha, noktus::TextureId::None, noktus::Layer2D::Window);
    renderer->Clear({0, 0, 0, 1}, true, 0.0f, false);
    renderer->Blit(renderer->SurfaceTexture(grab), {0, 0, 640, 480}, noktus::TextureId::None, {0, 0, 640, 480}, noktus::Filter::Nearest);
    renderer->EndTick();
    Check("a linear grab copied onto the screen after the finish is as it was", Middle(*renderer), Level(0.3));

    // A grab copied into an 8-bit texture while the world is still linear: the frame finishes first.
    renderer->BeginTick();
    Fill(*renderer, noktus::Pass::Ground, {0.3f, 0.3f, 0.3f, 1});
    renderer->GrabScreen(grab);
    renderer->Blit(renderer->SurfaceTexture(grab), {0, 0, 640, 480}, copy, {0, 0, 640, 480}, noktus::Filter::Nearest);
    renderer->Clear({0, 0, 0, 1}, true, 0.0f, false);
    Fill(*renderer, noktus::Pass::Menu, {1, 1, 1, 1}, noktus::Blend::Opaque, copy, noktus::Layer2D::Ui);
    renderer->EndTick();
    Check("a linear grab copied into a texture and shown is as it was", Middle(*renderer), Level(0.3));

    // A surface finished last frame, drawn on in part this frame while the world is linear: it's brought back first, so it isn't finished twice.
    const noktus::SurfaceId kept = renderer->Surface({.width = 640, .height = 480, .has_alpha = false});
    renderer->BeginTick();
    renderer->DrawTo(kept);
    Fill(*renderer, noktus::Pass::Water, {0.3f, 0.3f, 0.3f, 1});
    renderer->DrawTo(noktus::SurfaceId::None);
    renderer->EndTick();
    renderer->BeginTick();
    renderer->DrawTo(kept);
    Fill(*renderer, noktus::Pass::Water, {1, 1, 1, 0}, noktus::Blend::Alpha);
    renderer->DrawTo(noktus::SurfaceId::None);
    Fill(*renderer, noktus::Pass::Water, {1, 1, 1, 1}, noktus::Blend::Opaque, renderer->SurfaceTexture(kept));
    renderer->EndTick();
    Check("a finished surface drawn on again isn't finished twice", Middle(*renderer), Level(0.3));

    // Part of the linear screen copied into it, as water copies what it shows: the rest of it isn't finished twice either.
    renderer->BeginTick();
    Fill(*renderer, noktus::Pass::Ground, {0.6f, 0.6f, 0.6f, 1});
    renderer->Blit(noktus::TextureId::None, {0, 0, 320, 480}, renderer->SurfaceTexture(kept), {0, 0, 320, 480}, noktus::Filter::Nearest);
    Fill(*renderer, noktus::Pass::Water, {1, 1, 1, 1}, noktus::Blend::Opaque, renderer->SurfaceTexture(kept));
    renderer->EndTick();
    Check("a finished surface given part of the linear screen keeps the rest as it was", Middle(*renderer), Level(0.3));

    // Near white, where the tone map eases: kept in a surface that's given part of the screen frame after frame, it neither brightens nor drifts.
    renderer->BeginTick();
    Fill(*renderer, noktus::Pass::Ground, {0.95f, 0.95f, 0.95f, 1});
    renderer->EndTick();
    const int bright = Middle(*renderer);
    renderer->BeginTick();
    renderer->DrawTo(kept);
    Fill(*renderer, noktus::Pass::Water, {0.95f, 0.95f, 0.95f, 1});
    renderer->DrawTo(noktus::SurfaceId::None);
    renderer->EndTick();
    for (int frame = 0; frame < 10; frame++) {
        renderer->BeginTick();
        Fill(*renderer, noktus::Pass::Ground, {0.2f, 0.2f, 0.2f, 1});
        renderer->Blit(noktus::TextureId::None, {0, 0, 320, 480}, renderer->SurfaceTexture(kept), {0, 0, 320, 480}, noktus::Filter::Nearest);
        Fill(*renderer, noktus::Pass::Water, {1, 1, 1, 1}, noktus::Blend::Opaque, renderer->SurfaceTexture(kept));
        renderer->EndTick();
    }
    Check("near white kept in a surface given part of the screen ten frames running is as drawn", Middle(*renderer), bright);
    renderer->DestroyTexture(renderer->SurfaceTexture(kept));

    // A surface drawn in linear light, then drawn on in part after an effect has put the screen in the encoding: the rest of it is converted with it,
    // so it holds one kind throughout.
    const noktus::SurfaceId mixed = renderer->Surface({.width = 640, .height = 480, .has_alpha = false});
    renderer->BeginTick();
    renderer->DrawTo(mixed);
    Fill(*renderer, noktus::Pass::Ground, {0.5f, 0.5f, 0.5f, 1}, noktus::Blend::Opaque, noktus::TextureId::None, noktus::Layer2D::World, 640.0f, 480.0f, true);
    renderer->DrawTo(noktus::SurfaceId::None);
    Fill(*renderer, noktus::Pass::Effects, {0, 0, 0, 0}, noktus::Blend::Additive, noktus::TextureId::None, noktus::Layer2D::World, 640.0f, 480.0f, true);
    renderer->DrawTo(mixed);
    Fill(*renderer, noktus::Pass::Effects, {0.2f, 0.2f, 0.2f, 1}, noktus::Blend::Opaque, noktus::TextureId::None, noktus::Layer2D::World, 640.0f, 480.0f, false, 320.0f);
    renderer->DrawTo(noktus::SurfaceId::None);
    Fill(*renderer, noktus::Pass::Effects, {1, 1, 1, 1}, noktus::Blend::Opaque, renderer->SurfaceTexture(mixed));
    renderer->EndTick();
    Check("a surface drawn on in part across a change of kind keeps the rest as drawn", Middle(*renderer), 128);
    renderer->DestroyTexture(renderer->SurfaceTexture(mixed));

    renderer->DestroyTexture(copy);
    renderer->DestroyTexture(renderer->SurfaceTexture(grab));
    renderer->DestroyTexture(art);
}

} // namespace

// A soft-edged cutout (filtered alpha, solid inside: a fence, a leaf) blends its edges as the game's art does, whether an effect came before it or not.
// Its texture is clear on the left and solid on the right, white, filtered, over mid grey, and the pixel read is partway across the edge between.
int SoftEdge(noktus::Renderer &renderer, noktus::TextureId edge, bool effect_first) {
    renderer.BeginTick();
    Fill(renderer, noktus::Pass::Ground, {0.5f, 0.5f, 0.5f, 1}, noktus::Blend::Opaque, noktus::TextureId::None, noktus::Layer2D::World, 640, 480, true);
    if (effect_first) {
        // Adds nothing, but it's an effect: the screen goes to the encoding for it.
        Fill(renderer, noktus::Pass::Ground, {0, 0, 0, 1}, noktus::Blend::Additive, noktus::TextureId::None, noktus::Layer2D::World, 640, 480, true);
    }
    const std::array<noktus::Vertex2D, 4> quad = {noktus::Vertex2D{.x = 0, .y = 0, .depth = 1, .u = 0, .v = 0, .color = {1, 1, 1, 1}},
                                                  noktus::Vertex2D{.x = 640, .y = 0, .depth = 1, .u = 2, .v = 0, .color = {1, 1, 1, 1}},
                                                  noktus::Vertex2D{.x = 640, .y = 480, .depth = 1, .u = 2, .v = 1, .color = {1, 1, 1, 1}},
                                                  noktus::Vertex2D{.x = 0, .y = 480, .depth = 1, .u = 0, .v = 1, .color = {1, 1, 1, 1}}};
    noktus::Draw2D draw;
    draw.layer = noktus::Layer2D::World;
    draw.vertices = quad;
    draw.material.fogged = false;
    draw.material.lit = false;
    draw.material.depth_test = noktus::DepthTest::NearerOrEqual;
    draw.material.depth_write = true; // as a fence does: what writes no depth is a decal
    draw.material.blend = noktus::Blend::Alpha;
    draw.material.albedo = edge;
    draw.material.filter = noktus::Filter::Linear;
    draw.material.alpha_test = noktus::AlphaTest::Greater;
    draw.material.alpha_reference = 0.0f;
    draw.material.black_is_clear = false;
    renderer.SetPass(noktus::Pass::Ground);
    renderer.Draw(draw);
    renderer.EndTick();
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(renderer, &width, &height);
    return pixels[(static_cast<std::size_t>(height / 2) * width + width * 3 / 8) * 4]; // a quarter of the way into the edge's ramp
}

void SoftEdges() {
    TestWindow         window(640, 480);
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    host.linear = true;
    auto                              renderer = noktus::CreateVulkanRenderer(host);
    const noktus::TextureId           edge = renderer->CreateTexture({.name = "soft edge", .width = 2, .height = 1, .has_alpha = true});
    const std::array<std::uint8_t, 8> texels = {255, 255, 255, 0, 255, 255, 255, 255}; // white throughout, so only its alpha ramps across the edge
    renderer->UpdateTexture(edge, 0, {0, 0, 2, 1}, texels);
    const int alone = SoftEdge(*renderer, edge, false);
    const int after_effect = SoftEdge(*renderer, edge, true);
    Check("a soft edge after an effect looks as one before any", after_effect, alone);
    // Blended in the encoding, as the art was: a quarter white over grey 128 gives the encoded mix (159), not light's (171).
    Check("a soft edge blends as the game's art does", alone, 128 + (255 - 128) / 4, 3);
    renderer->DestroyTexture(edge);
}

// A surface of this grey, solid or see-through, half in grey fog of 0.8, drawn among the world: what's left at the middle (step 11: fog in light).
int Fogged(bool in_light, float grey, noktus::Blend blend = noktus::Blend::Opaque, float alpha = 1.0f) {
    TestWindow         window(640, 480);
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    host.linear = true;
    host.fog_in_light = in_light;
    auto                                  renderer = noktus::CreateVulkanRenderer(host);
    const noktus::Color                   colour = {grey, grey, grey, alpha};
    const std::array<noktus::Vertex2D, 4> quad = {
        noktus::Vertex2D{.x = 0,   .y = 0,   .depth = 1, .color = colour, .fog = 0.5f},
        noktus::Vertex2D{.x = 640, .y = 0,   .depth = 1, .color = colour, .fog = 0.5f},
        noktus::Vertex2D{.x = 640, .y = 480, .depth = 1, .color = colour, .fog = 0.5f},
        noktus::Vertex2D{.x = 0,   .y = 480, .depth = 1, .color = colour, .fog = 0.5f}
    };
    noktus::Draw2D draw;
    draw.layer = noktus::Layer2D::World;
    draw.vertices = quad;
    draw.material.fogged = true;
    draw.material.fog_color = {0.8f, 0.8f, 0.8f, 1};
    draw.material.lit = false;
    draw.material.depth_test = noktus::DepthTest::NearerOrEqual;
    draw.material.depth_write = true;
    draw.material.blend = blend;
    renderer->BeginTick();
    renderer->SetPass(noktus::Pass::Ground);
    renderer->Draw(draw);
    renderer->EndTick();
    return Middle(*renderer);
}

void Fog() {
    // Mixed in the display's encoding, as the game's: half of 0.35 and half of 0.8 (147); half of 0.05 and half of 0.8 (108).
    Check("fog in the encoding: a middling surface half in fog", Fogged(false, 0.35f), 147);
    Check("fog in the encoding: a dark surface half in fog", Fogged(false, 0.05f), 108);
    // In light: a middling surface fogs as the game's did, a dark one is lifted more, as fog in light lifts what's dark.
    const int middling = Fogged(true, 0.35f);
    const int dark = Fogged(true, 0.05f);
    std::printf("fog in light: a middling surface %d, a dark one %d\n", middling, dark);
    Check("fog in light: a middling surface fogs as the game's did", middling, 147);
    Check("fog in light: a dark surface is lifted more than in the encoding", dark > 108 + 5 ? 1 : 0, 1, 0);
    // A model's see-through parts (a tree house's trunk and vines) fog as its solid walls do: half see-through over black, half of what a solid one
    // shows, in light and in the encoding alike (classed Transparent, where an alpha-blended draw that's whole everywhere counts as solid).
    const int seen_through = Fogged(true, 0.05f, noktus::Blend::Alpha, 0.5f);
    std::printf("fog in light: a half see-through dark surface %d\n", seen_through);
    Check("fog in light: a see-through surface fogs as a solid one", seen_through, dark / 2, 2);
    Check("fog in the encoding: a see-through surface fogs as a solid one", Fogged(false, 0.05f, noktus::Blend::Alpha, 0.5f), 108 / 2, 2);
}

int main() {
    Fog();
    Run(false, 0.0f);
    SoftEdges();
    Run(true, 0.0f);
    Run(true, 0.04f);
    std::printf("%s\n", g_failures == 0 ? "all passed" : "FAILURES");
    return g_failures == 0 ? 0 : 1;
}
