#include <array>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "classes.hpp"

// Each draw's class, from what the draw is alone.
namespace {

using noktus::AlphaFacts;
using noktus::AlphaTest;
using noktus::Blend;
using noktus::ClassInput;
using noktus::DrawClass;
using noktus::Material;

int g_failures = 0;

void Check(const char *what, bool passed) {
    std::printf("%s %s\n", passed ? "ok    " : "FAILED", what);
    g_failures += passed ? 0 : 1;
}

DrawClass ClassOf(const Material &material, const AlphaFacts *texture = nullptr, float vertex_alpha = 1.0f, bool flat = false, noktus::Layer2D layer = noktus::Layer2D::World,
                  bool texture_has_alpha = true) {
    ClassInput input;
    input.material = &material;
    input.flat = flat;
    input.layer = layer;
    input.min_vertex_alpha = vertex_alpha;
    input.texture = texture;
    input.texture_has_alpha = texture_has_alpha;
    return noktus::Classify(input).draw_class;
}

Material Blended(AlphaTest test = AlphaTest::Always, float reference = 0.0f, noktus::Filter filter = noktus::Filter::Nearest) {
    Material material;
    material.blend = Blend::Alpha;
    material.alpha_test = test;
    material.alpha_reference = reference;
    material.filter = filter;
    material.albedo = static_cast<noktus::TextureId>(1);
    return material;
}

AlphaFacts Facts(std::vector<std::uint8_t> alphas, bool black = false) {
    std::vector<std::uint8_t> pixels;
    for (const std::uint8_t alpha : alphas) {
        const std::uint8_t shade = black ? 0 : 200;
        pixels.insert(pixels.end(), {shade, shade, shade, alpha});
    }
    return noktus::ScanAlpha(pixels);
}

} // namespace

int main() {
    const AlphaFacts solid = Facts({255, 255});
    const AlphaFacts holes = Facts({0, 255});
    const AlphaFacts soft = Facts({128, 255});
    const AlphaFacts unseen;
    Check("alpha facts: clear texels, black, and the faintest of the rest", holes.known && holes.has_zero && !holes.has_black && solid.min_nonzero == 1.0f && soft.min_nonzero == 128.0f / 255.0f);
    AlphaFacts merged = solid;
    noktus::Merge(merged, holes);
    noktus::Merge(merged, soft);
    Check("merged facts cover everything seen", merged.has_zero && merged.min_nonzero == 128.0f / 255.0f);

    Material shadow;
    shadow.shadow_volume = noktus::ShadowVolume::Enter;
    Check("a shadow volume", ClassOf(shadow) == DrawClass::ShadowVolume);
    Check("2D in the interface", ClassOf(Blended(), &solid, 1.0f, true, noktus::Layer2D::Ui) == DrawClass::Interface);
    Check("2D over the frame", ClassOf(Blended(), &solid, 1.0f, true, noktus::Layer2D::Cover) == DrawClass::Screen);
    Material ignores = Blended();
    ignores.depth_test = noktus::DepthTest::Always;
    Check("a draw that ignores depth", ClassOf(ignores, &solid) == DrawClass::Screen);
    Material additive = Blended();
    additive.blend = Blend::Additive;
    Check("an additive effect", ClassOf(additive, &solid) == DrawClass::Effect);
    Material opaque;
    Check("an opaque blend writing depth", ClassOf(opaque) == DrawClass::Opaque);
    Material opaque_tested;
    opaque_tested.alpha_test = AlphaTest::Greater;
    Check("an opaque blend whose alpha test leaves holes", ClassOf(opaque_tested) == DrawClass::Cutout);
    Material no_depth = Blended();
    no_depth.depth_write = false;
    Check("blended, writing no depth: a decal", ClassOf(no_depth, &solid) == DrawClass::Decal);

    Check("blended, but solid everywhere", ClassOf(Blended(), &solid) == DrawClass::Opaque);
    Check("blended, with faint vertices", ClassOf(Blended(), &solid, 0.5f) == DrawClass::Transparent);
    Check("vertices bright enough to make a faint texture solid", ClassOf(Blended(), &soft, 2.0f) == DrawClass::Opaque);
    Check("a faint texture", ClassOf(Blended(), &soft) == DrawClass::Transparent);
    Check("clear texels thrown away, unfiltered", ClassOf(Blended(AlphaTest::Greater, 0.0f), &holes) == DrawClass::Cutout);
    Check("clear texels kept write depth where nothing shows", ClassOf(Blended(), &holes) == DrawClass::Transparent);
    Check("filtered holes thrown away by the test are cutouts, by the owner's choice", ClassOf(Blended(AlphaTest::Greater, 0.0f, noktus::Filter::Linear), &holes) == DrawClass::Cutout);
    Check("but filtered holes the test keeps are transparent", ClassOf(Blended(AlphaTest::Always, 0.0f, noktus::Filter::Linear), &holes) == DrawClass::Transparent);
    AlphaFacts soft_holes = Facts({0, 128, 255});
    Check("and so are filtered holes in a texture that's faint elsewhere", ClassOf(Blended(AlphaTest::Greater, 0.0f, noktus::Filter::Linear), &soft_holes) == DrawClass::Transparent);
    Check("unless the test keeps only what's solid", ClassOf(Blended(AlphaTest::GreaterOrEqual, 1.0f, noktus::Filter::Linear), &holes) == DrawClass::Cutout);
    Check("a texture whose pixels aren't seen", ClassOf(Blended(AlphaTest::Greater, 0.0f), &unseen) == DrawClass::Transparent);

    Material black_clear = Blended(AlphaTest::Greater, 0.0f);
    black_clear.black_is_clear = true;
    black_clear.missing_alpha = 1.0f;
    const AlphaFacts with_black = Facts({255, 255}, true);
    Check("no alpha of its own, with black clear: a cutout", ClassOf(black_clear, &with_black, 1.0f, false, noktus::Layer2D::World, false) == DrawClass::Cutout);
    Check("and solid where there's no black", ClassOf(black_clear, &solid, 1.0f, false, noktus::Layer2D::World, false) == DrawClass::Opaque);
    Check("but not when its pixels aren't seen", ClassOf(black_clear, &unseen, 1.0f, false, noktus::Layer2D::World, false) == DrawClass::Transparent);
    black_clear.filter = noktus::Filter::Linear;
    Check("black decides after filtering, so its edges are clear or solid", ClassOf(black_clear, &with_black, 1.0f, false, noktus::Layer2D::World, false) == DrawClass::Cutout);

    std::puts(g_failures == 0 ? "classes: passed" : "classes: FAILED");
    return g_failures == 0 ? 0 : 1;
}
