#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "test_window.hpp"

// Depth of field and heat haze (Renderer::ApplyFocus): what's far is blurred or bent, what's near stays as drawn, and nothing near bleeds into the far.
namespace {

constexpr noktus::Mat4 kIdentity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
// Eye to clip with w the eye's depth and depth one over it, near being more, as Noktus's depth goes. Column by column.
constexpr noktus::Mat4 kPerspective = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0};

int g_failures = 0;

void Check(const char *what, bool passed) {
    std::printf("%s %s\n", passed ? "ok    " : "FAILED", what);
    g_failures += passed ? 0 : 1;
}

// A wall at a depth filling the left or right half of the frame, its texture repeated across it u_span times.
std::array<noktus::Vertex3D, 4> Wall(float z, bool left, float u_span = 32.0f) {
    const noktus::Color white = {1, 1, 1, 1};
    const float         a = left ? -z : 0.0f;
    const float         b = left ? 0.0f : z;
    return {noktus::Vertex3D{.position = {a, -z, z}, .u = 0, .v = 0, .color = white}, noktus::Vertex3D{.position = {b, -z, z}, .u = u_span, .v = 0, .color = white},
            noktus::Vertex3D{.position = {b, z, z}, .u = u_span, .v = 1, .color = white}, noktus::Vertex3D{.position = {a, z, z}, .u = 0, .v = 1, .color = white}};
}

std::vector<int> Row(noktus::Renderer &renderer, noktus::TextureId stripes, const noktus::Focus *focus, float far_u_span = 32.0f) {
    constexpr std::array<std::uint32_t, 6> indices = {0, 1, 2, 0, 2, 3};
    noktus::MeshDraw                       wall;
    wall.transform = wall.local = wall.projection = kIdentity;
    wall.material.albedo = stripes;
    wall.material.filter = noktus::Filter::Nearest;
    wall.material.wrap_u = noktus::Wrap::Repeat;
    wall.material.lit = false;
    wall.material.fogged = false;
    wall.material.black_is_clear = false;
    wall.material.depth_test = noktus::DepthTest::NearerOrEqual;
    wall.vertex_colors = true;
    wall.index_count = 6;
    renderer.BeginTick();
    renderer.SetPass(noktus::Pass::Ground);
    const auto near = Wall(2.0f, true);
    const auto far = Wall(50.0f, false, far_u_span);
    renderer.Draw(near, indices, wall);
    renderer.Draw(far, indices, wall);
    if (focus != nullptr) {
        renderer.SetPass(noktus::Pass::DepthOfField);
        renderer.ApplyFocus(*focus);
    }
    renderer.EndTick();
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(renderer, &width, &height);
    std::vector<int>                row(width);
    for (std::uint32_t x = 0; x < width; x++) {
        row[x] = pixels[(static_cast<std::size_t>(height / 2) * width + x) * 4];
    }
    return row;
}

// How much neighbouring pixels differ, over a span: stripes are sharp, blur takes it down.
double Detail(const std::vector<int> &row, std::size_t from, std::size_t to) {
    double sum = 0.0;
    for (std::size_t x = from + 1; x < to; x++) {
        sum += std::abs(row[x] - row[x - 1]);
    }
    return sum / static_cast<double>(to - from - 1);
}

int Changed(const std::vector<int> &a, const std::vector<int> &b, std::size_t from, std::size_t to) {
    int changed = 0;
    for (std::size_t x = from; x < to; x++) {
        changed += a[x] != b[x] ? 1 : 0;
    }
    return changed;
}

} // namespace

int main() {
    TestWindow         window(640, 480);
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    host.tick_rate = 60.0;
    {
        auto renderer = noktus::CreateVulkanRenderer(host);
        renderer->SetCamera({kIdentity, kPerspective});
        const noktus::TextureId          stripes = renderer->CreateTexture({.name = "focus stripes", .width = 2, .height = 1, .has_alpha = false});
        const std::array<std::uint8_t, 8> texels = {0, 0, 0, 255, 255, 255, 255, 255};
        renderer->UpdateTexture(stripes, 0, {0, 0, 2, 1}, texels);

        const std::vector<int> sharp = Row(*renderer, stripes, nullptr);
        const noktus::Focus    blur = {.near = 5.0f, .near_band = 5.0f, .near_blur = 0.5f, .near_spread = 0.004f, .far = 10.0f, .far_band = 10.0f, .far_blur = 1.0f, .far_spread = 0.008f};
        const std::vector<int> blurred = Row(*renderer, stripes, &blur);
        const double           far_before = Detail(sharp, 340, 620);
        const double           far_after = Detail(blurred, 340, 620);
        std::printf("detail far: %.1f sharp, %.1f with depth of field; near pixels changed %d\n", far_before, far_after, Changed(sharp, blurred, 0, 318));
        Check("what's beyond the focus is blurred", far_after < far_before * 0.5);
        Check("what's in focus stays as drawn, edge and all", Changed(sharp, blurred, 0, 318) == 0);
        // The spread is the game's to say: a wider one takes more away.
        noktus::Focus wider = blur;
        wider.far_spread = 0.016f;
        const double far_wider = Detail(Row(*renderer, stripes, &wider), 340, 620);
        std::printf("detail far with twice the spread: %.1f\n", far_wider);
        Check("a wider spread blurs more", far_wider < far_after * 0.8);
        // And as wide as asked: the far wall black then white, one edge across its middle, blurred by a deviation of a fiftieth of the height (9.6
        // pixels), whose rise from a tenth to nine tenths a Gaussian makes 2.563 deviations wide.
        const auto rise = [&](const noktus::Focus &focus) {
            const std::vector<int> edge = Row(*renderer, stripes, &focus, 1.0f);
            int                    from = -1;
            int                    to = -1;
            for (int x = 340; x < 620; x++) {
                from = from < 0 && edge[x] >= 26 ? x : from;
                to = to < 0 && edge[x] >= 230 ? x : to;
            }
            return from > 0 && to > from ? to - from : 0;
        };
        const double expected = 2.563 * 9.6;
        const int    far_only = rise({.far = 10.0f, .far_band = 10.0f, .far_blur = 1.0f, .far_spread = 0.02f});
        // Carried on from a near blur of half that spread, all of it laid, the far blur comes out as wide.
        const int carried = rise({.near = 5.0f, .near_band = 5.0f, .near_blur = 1.0f, .near_spread = 0.01f, .far = 10.0f, .far_band = 10.0f, .far_blur = 1.0f, .far_spread = 0.02f});
        std::printf("edge rises over %d pixels, %d carried on from the near blur; a Gaussian of 9.6 over %.1f\n", far_only, carried, expected);
        Check("the spread is as wide as asked", std::abs(far_only - expected) <= 0.15 * expected);
        Check("carried on from the near blur, as wide again", std::abs(carried - expected) <= 0.15 * expected);

        const noktus::Focus    heat = {.haze = 0.01f, .haze_start = 10.0f, .haze_end = 30.0f};
        const std::vector<int> hazed = Row(*renderer, stripes, &heat);
        std::printf("haze: far pixels changed %d, near %d\n", Changed(sharp, hazed, 330, 640), Changed(sharp, hazed, 0, 318));
        Check("what's far is bent by the haze", Changed(sharp, hazed, 330, 640) > 20);
        Check("what's near the haze leaves alone", Changed(sharp, hazed, 0, 318) == 0);
        // The air moves with time: the next tick's bends differ.
        const std::vector<int> later = Row(*renderer, stripes, &heat);
        Check("the haze moves from tick to tick", Changed(hazed, later, 330, 640) > 0);
        // A distance that isn't one changes nothing, rather than writing NaN over the screen.
        const noktus::Focus    broken = {.far = std::nanf(""), .far_band = 10.0f, .far_blur = 1.0f, .far_spread = 0.008f, .haze = 0.01f, .haze_start = 10.0f, .haze_end = INFINITY};
        const std::vector<int> untouched = Row(*renderer, stripes, &broken);
        Check("settings that aren't finite are refused", Changed(sharp, untouched, 0, 640) == 0);
        renderer->DestroyTexture(stripes);
    }
    std::printf("%s\n", g_failures == 0 ? "all passed" : "FAILURES");
    return g_failures == 0 ? 0 : 1;
}
