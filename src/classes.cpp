#include "classes.hpp"

#include <algorithm>
#include <array>

namespace noktus {

namespace {

constexpr std::array<const char *, static_cast<std::size_t>(ClassRule::Count)> kRuleTexts = {
    "a shadow volume, or the darkening it marks",
    "2D in the interface's layer",
    "2D over the whole frame",
    "ignores depth",
    "writes no colour",
    "an effect's blend",
    "its alpha test keeps nothing",
    "writes no depth: a decal over what's drawn",
    "opaque blend",
    "opaque blend, with an alpha test that leaves holes",
    "black may be clear, in a texture whose pixels aren't seen",
    "a texture whose pixels aren't seen",
    "alpha-tested holes, with edges filtering softens",
    "its texture's alpha is between clear and solid",
    "its vertices' alpha is between clear and solid",
    "clear texels kept, writing depth where nothing shows",
    "solid, with clear texels thrown away",
    "alpha blended, but solid everywhere it draws",
};

} // namespace

const char *RuleText(ClassRule rule) {
    return rule < ClassRule::Count ? kRuleTexts[static_cast<std::size_t>(rule)] : "";
}

AlphaFacts ScanAlpha(std::span<const std::uint8_t> pixels) {
    AlphaFacts facts;
    facts.known = true;
    std::uint8_t faintest = 255;
    for (std::size_t i = 0; i + 4 <= pixels.size(); i += 4) {
        const std::uint8_t alpha = pixels[i + 3];
        facts.has_zero = facts.has_zero || alpha == 0;
        facts.has_black = facts.has_black || (pixels[i] == 0 && pixels[i + 1] == 0 && pixels[i + 2] == 0);
        if (alpha != 0) {
            faintest = std::min(faintest, alpha);
        }
    }
    facts.min_nonzero = static_cast<float>(faintest) / 255.0f;
    return facts;
}

void Merge(AlphaFacts &into, const AlphaFacts &from) {
    if (!into.known) {
        into = from;
        return;
    }
    into.known = from.known;
    into.has_zero = into.has_zero || from.has_zero;
    into.has_black = into.has_black || from.has_black;
    into.min_nonzero = std::min(into.min_nonzero, from.min_nonzero);
}

namespace {

// As draw2d.frag's Passes: whether a fragment of this alpha is kept.
bool Keeps(AlphaTest test, float reference, float alpha) {
    switch (test) {
        case AlphaTest::Always:
            return true;
        case AlphaTest::Never:
            return false;
        case AlphaTest::Less:
            return alpha < reference;
        case AlphaTest::LessOrEqual:
            return alpha <= reference;
        case AlphaTest::Equal:
            return alpha == reference;
        case AlphaTest::GreaterOrEqual:
            return alpha >= reference;
        case AlphaTest::Greater:
            return alpha > reference;
        case AlphaTest::NotEqual:
            return alpha != reference;
    }
    return true;
}

} // namespace

Classed Classify(const ClassInput &input) {
    const Material &material = *input.material;
    if (material.shadow_volume != ShadowVolume::None) {
        return {DrawClass::ShadowVolume, ClassRule::ShadowVolume};
    }
    if (input.flat && (input.layer == Layer2D::Ui || input.over_the_window)) {
        return {DrawClass::Interface, ClassRule::Interface2D};
    }
    if (input.flat && (input.layer == Layer2D::Window || input.layer == Layer2D::Cover)) {
        return {DrawClass::Screen, ClassRule::Screen2D};
    }
    if (material.depth_test == DepthTest::Always) {
        return {DrawClass::Screen, ClassRule::IgnoresDepth};
    }
    if (!material.writes_color) {
        return {DrawClass::Transparent, ClassRule::WritesNoColour};
    }
    switch (material.blend) {
        case Blend::Opaque:
        case Blend::Alpha:
            break;
        case Blend::Additive:
        case Blend::AddFixed:
        case Blend::Subtractive:
        case Blend::Darken:
        case Blend::Screen:
        case Blend::AlphaOnly:
            return {DrawClass::Effect, ClassRule::EffectBlend};
    }
    if (material.alpha_test == AlphaTest::Never) {
        return {DrawClass::Transparent, ClassRule::KeepsNothing};
    }
    if (!material.depth_write) {
        return {DrawClass::Decal, ClassRule::WritesNoDepth};
    }
    if (material.blend == Blend::Opaque) {
        return material.alpha_test == AlphaTest::Always ? Classed{DrawClass::Opaque, ClassRule::OpaqueBlend} : Classed{DrawClass::Cutout, ClassRule::OpaqueTested};
    }

    // Alpha blended, so the texel alphas it can meet decide. Zero is a texel that's clear; the rest start at the faintest.
    const bool textured = input.texture != nullptr && material.albedo != TextureId::None;
    // With no alpha of its own a texel is clear or missing_alpha, decided after filtering, so its edges can't come in between.
    bool       filtered_alpha = false;
    bool       zero = false;
    float      faintest = 1.0f;
    if (textured && (material.ignore_texture_alpha || !input.texture_has_alpha)) {
        if (material.black_is_clear && !input.texture->known) {
            return {DrawClass::Transparent, ClassRule::UnseenBlack};
        }
        zero = material.black_is_clear && input.texture->has_black;
        faintest = material.missing_alpha;
    } else if (textured) {
        if (!input.texture->known) {
            return {DrawClass::Transparent, ClassRule::UnseenTexture};
        }
        zero = input.texture->has_zero;
        faintest = input.texture->min_nonzero;
        filtered_alpha = material.filter == Filter::Linear;
    }
    if (faintest <= 0.0f) {
        zero = true;
        faintest = 1.0f;
    }
    // The faintest fragment that isn't clear, and whether it's kept: an alpha test that keeps only what's solid makes the rest holes. Filtering blends clear
    // texels into their neighbours, so their edges come in every alpha between.
    const float least = zero && filtered_alpha ? 0.0f : input.min_vertex_alpha * faintest;
    const bool  threshold = material.alpha_test == AlphaTest::Greater || material.alpha_test == AlphaTest::GreaterOrEqual;
    const float least_kept = threshold ? std::max(least, material.alpha_reference) : least;
    if (least_kept < 1.0f) {
        // Alpha-tested holes with filtered edges are drawn as cutouts, as modern renderers do (owner's decision, 2026-11-07): their edge pixels blend with
        // what's already drawn, so they can differ where the order changes, which TAA smooths.
        // Only where what isn't clear is solid, so that only the edges blend.
        const bool solid_inside = std::max(input.min_vertex_alpha * faintest, threshold ? material.alpha_reference : 0.0f) >= 1.0f;
        if (zero && filtered_alpha && solid_inside && !Keeps(material.alpha_test, material.alpha_reference, 0.0f)) {
            return {DrawClass::Cutout, ClassRule::SoftEdges};
        }
        return {DrawClass::Transparent, input.min_vertex_alpha < 1.0f ? ClassRule::PartAlphaVertices : ClassRule::PartAlphaTexture};
    }
    const bool clear_kept = zero && Keeps(material.alpha_test, material.alpha_reference, 0.0f);
    if (clear_kept) {
        return {DrawClass::Transparent, ClassRule::ClearKept};
    }
    const bool holes = zero || least < 1.0f;
    return holes ? Classed{DrawClass::Cutout, ClassRule::CutoutSolid} : Classed{DrawClass::Opaque, ClassRule::SolidBlended};
}

} // namespace noktus
