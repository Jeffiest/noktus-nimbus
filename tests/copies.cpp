#include <array>
#include <cstdio>
#include <string_view>
#include <vector>

#include "test_window.hpp"

// Copies within one texture, and copies keeping their place among a tick's draws: what texture animations rely on.
namespace {

constexpr std::array<std::uint8_t, 16> kStripes = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255}; // red, green, blue, white

int g_failures = 0;

// Draws the four-texel texture across a part of the frame, one column per texel.
void DrawTexture(noktus::Renderer &renderer, noktus::TextureId texture, float left, float right) {
    const noktus::Color             white = {1, 1, 1, 1};
    const std::array<noktus::Vertex2D, 4> quad = {noktus::Vertex2D{.x = left, .y = 0, .u = 0, .v = 0, .color = white}, noktus::Vertex2D{.x = right, .y = 0, .u = 4, .v = 0, .color = white},
                                                  noktus::Vertex2D{.x = right, .y = 480, .u = 4, .v = 1, .color = white}, noktus::Vertex2D{.x = left, .y = 480, .u = 0, .v = 1, .color = white}};
    noktus::Draw2D draw;
    draw.vertices = quad;
    draw.material.albedo = texture;
    draw.material.filter = noktus::Filter::Nearest;
    draw.material.black_is_clear = false;
    draw.material.fogged = false;
    draw.material.lit = false;
    draw.material.depth_test = noktus::DepthTest::Always;
    draw.material.depth_write = false;
    renderer.Draw(draw);
}

// The colour at each of the four columns of a part of the frame, as one letter each.
std::array<char, 5> Columns(noktus::Renderer &renderer, float left, float right) {
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(renderer, &width, &height);
    std::array<char, 5>             out = {};
    for (int column = 0; column < 4; column++) {
        const float         x = left + (right - left) * (static_cast<float>(column) + 0.5f) / 4.0f;
        const std::uint8_t *pixel = pixels.data() + (static_cast<std::size_t>(240) * width + static_cast<std::size_t>(x)) * 4;
        const bool          r = pixel[0] > 128, g = pixel[1] > 128, b = pixel[2] > 128;
        out[static_cast<std::size_t>(column)] = r && g && b ? 'W' : r ? 'R' : g ? 'G' : b ? 'B' : '.';
    }
    return out;
}

void Expect(const char *what, const std::array<char, 5> &got, const char *wanted) {
    const bool passed = std::string_view(got.data()) == wanted;
    std::printf("%s: %s, wanted %s\n", what, got.data(), wanted);
    g_failures += passed ? 0 : 1;
}

noktus::TextureId Stripes(noktus::Renderer &renderer) {
    const noktus::TextureId texture = renderer.CreateTexture({.name = "stripes", .width = 4, .height = 1});
    renderer.UpdateTexture(texture, 0, {0, 0, 4, 1}, kStripes);
    return texture;
}

} // namespace

int main() {
    TestWindow window;
    {
        auto renderer = noktus::CreateVulkanRenderer(window.Host());

        // A frame sliding along its own sheet, overlapping itself.
        const noktus::TextureId overlapping = Stripes(*renderer);
        renderer->BeginTick();
        renderer->Blit(overlapping, {0, 0, 3, 1}, overlapping, {1, 0, 3, 1}, noktus::Filter::Nearest);
        DrawTexture(*renderer, overlapping, 0, 640);
        renderer->EndTick();
        Expect("overlapping, in a tick", Columns(*renderer, 0, 640), "RRGB");

        // What's already drawn this tick keeps the old picture.
        const noktus::TextureId ordered = Stripes(*renderer);
        renderer->BeginTick();
        DrawTexture(*renderer, ordered, 0, 320);
        renderer->Blit(ordered, {3, 0, 1, 1}, ordered, {0, 0, 1, 1}, noktus::Filter::Nearest);
        DrawTexture(*renderer, ordered, 320, 640);
        renderer->EndTick();
        Expect("before the copy", Columns(*renderer, 0, 320), "RGBW");
        Expect("after the copy", Columns(*renderer, 320, 640), "WGBW");

        // Between ticks a copy runs at once.
        const noktus::TextureId between = Stripes(*renderer);
        renderer->Blit(between, {1, 0, 3, 1}, between, {0, 0, 3, 1}, noktus::Filter::Nearest);
        renderer->BeginTick();
        DrawTexture(*renderer, between, 0, 640);
        renderer->EndTick();
        Expect("between ticks", Columns(*renderer, 0, 640), "GBWW");

        // Destroyed between ticks, the GPU may still be drawing it: validation catches this going wrong.
        const noktus::TextureId destroyed = Stripes(*renderer);
        renderer->BeginTick();
        DrawTexture(*renderer, destroyed, 0, 640);
        renderer->EndTick();
        renderer->DestroyTexture(destroyed);
        for (int tick = 0; tick < 3; tick++) {
            renderer->BeginTick();
            renderer->EndTick();
        }

        // Updated during a tick, what's already drawn keeps the old picture.
        const noktus::TextureId updated = Stripes(*renderer);
        constexpr std::array<std::uint8_t, 4> black = {0, 0, 0, 255};
        renderer->BeginTick();
        DrawTexture(*renderer, updated, 0, 320);
        renderer->UpdateTexture(updated, 0, {0, 0, 1, 1}, black);
        DrawTexture(*renderer, updated, 320, 640);
        renderer->EndTick();
        Expect("before the update", Columns(*renderer, 0, 320), "RGBW");
        Expect("after the update", Columns(*renderer, 320, 640), ".GBW");

        // A rectangle whose end wraps round to a small number is still outside the texture.
        const noktus::TextureId kept = Stripes(*renderer);
        renderer->UpdateTexture(kept, 0, {0xFFFFFFFFu, 0, 1, 1}, black);
        renderer->UpdateTexture(kept, 0, {0x80000000u, 0x80000000u, 0x80000000u, 0x80000000u}, {});
        renderer->BeginTick();
        DrawTexture(*renderer, kept, 0, 640);
        renderer->EndTick();
        Expect("after updates outside the texture", Columns(*renderer, 0, 640), "RGBW");

        // Destroyed during a tick, a texture still shows in what's drawn before, and not in what's drawn after.
        const noktus::TextureId doomed = Stripes(*renderer);
        renderer->BeginTick();
        DrawTexture(*renderer, doomed, 0, 320);
        renderer->DestroyTexture(doomed);
        DrawTexture(*renderer, doomed, 320, 640);
        renderer->EndTick();
        Expect("drawn before it was destroyed", Columns(*renderer, 0, 320), "RGBW");
        Expect("drawn after it was destroyed", Columns(*renderer, 320, 640), "WWWW");

        // Destroyed during a tick, a texture's copies and updates still happen first, and later ones are refused.
        const noktus::TextureId source = Stripes(*renderer);
        const noktus::TextureId copied = Stripes(*renderer);
        renderer->BeginTick();
        renderer->UpdateTexture(source, 0, {0, 0, 1, 1}, black);
        renderer->Blit(source, {0, 0, 1, 1}, copied, {3, 0, 1, 1}, noktus::Filter::Nearest);
        renderer->DestroyTexture(source);
        renderer->Blit(source, {1, 0, 1, 1}, copied, {0, 0, 1, 1}, noktus::Filter::Nearest);
        DrawTexture(*renderer, copied, 0, 640);
        renderer->EndTick();
        Expect("copied from a texture destroyed later", Columns(*renderer, 0, 640), "RGB.");

        // Updates during a tick share a buffer made to fit, however large.
        const noktus::TextureId large = renderer->CreateTexture({.width = 4096, .height = 2100});
        std::vector<std::uint8_t> blue(std::size_t{4096} * 2100 * 4);
        for (std::size_t i = 0; i < blue.size(); i += 4) {
            blue[i + 2] = blue[i + 3] = 255;
        }
        renderer->BeginTick();
        renderer->UpdateTexture(large, 0, {0, 0, 4096, 2100}, blue);
        DrawTexture(*renderer, large, 0, 640);
        renderer->EndTick();
        Expect("after a very large update", Columns(*renderer, 0, 640), "BBBB");

        // A larger copy after a smaller one replaces the scratch image, which the tick may still be using.
        const noktus::TextureId warm = renderer->CreateTexture({.width = 16, .height = 16});
        const noktus::TextureId wide = renderer->CreateTexture({.width = 256, .height = 256});
        renderer->UpdateTexture(wide, 0, {0, 0, 4, 1}, kStripes);
        renderer->BeginTick();
        renderer->Blit(warm, {0, 0, 8, 8}, warm, {1, 1, 8, 8}, noktus::Filter::Nearest);
        renderer->Blit(wide, {0, 0, 200, 200}, wide, {1, 0, 200, 200}, noktus::Filter::Nearest);
        DrawTexture(*renderer, wide, 0, 640);
        renderer->EndTick();
        Expect("through a larger scratch image", Columns(*renderer, 0, 640), "RRGB");

        // Across two textures.
        const noktus::TextureId from = Stripes(*renderer);
        const noktus::TextureId to = Stripes(*renderer);
        renderer->BeginTick();
        renderer->Blit(from, {2, 0, 1, 1}, to, {0, 0, 1, 1}, noktus::Filter::Nearest);
        DrawTexture(*renderer, to, 0, 640);
        renderer->EndTick();
        Expect("between textures", Columns(*renderer, 0, 640), "BGBW");

        // A texture at twice the detail is addressed at its logical size: the same u, v and copy rectangles as the stripes at their own.
        const noktus::TextureId   detailed = renderer->CreateTexture({.name = "detailed", .width = 8, .height = 2, .logical_width = 4, .logical_height = 1});
        std::vector<std::uint8_t> doubled;
        for (int row = 0; row < 2; row++) {
            for (std::size_t x = 0; x < 8; x++) {
                doubled.insert(doubled.end(), kStripes.begin() + static_cast<std::ptrdiff_t>(x / 2 * 4), kStripes.begin() + static_cast<std::ptrdiff_t>(x / 2 * 4 + 4));
            }
        }
        renderer->UpdateTexture(detailed, 0, {0, 0, 8, 2}, doubled);
        renderer->BeginTick();
        DrawTexture(*renderer, detailed, 0, 640);
        renderer->EndTick();
        Expect("at twice the detail", Columns(*renderer, 0, 640), "RGBW");
        const noktus::TextureId plain = Stripes(*renderer);
        renderer->BeginTick();
        renderer->Blit(detailed, {2, 0, 1, 1}, plain, {0, 0, 1, 1}, noktus::Filter::Nearest);
        DrawTexture(*renderer, plain, 0, 640);
        renderer->EndTick();
        Expect("from twice the detail", Columns(*renderer, 0, 640), "BGBW");
        renderer->BeginTick();
        renderer->Blit(plain, {1, 0, 1, 1}, detailed, {3, 0, 1, 1}, noktus::Filter::Nearest);
        DrawTexture(*renderer, detailed, 0, 640);
        renderer->EndTick();
        Expect("into twice the detail", Columns(*renderer, 0, 640), "RGBG");
    }
    std::puts(g_failures == 0 ? "copies: passed" : "copies: FAILED");
    return g_failures == 0 ? 0 : 1;
}
