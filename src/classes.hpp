#pragma once

#include <cstdint>
#include <span>

#include "noktus/scene.hpp"
#include "noktus/vulkan_renderer.hpp"

namespace noktus {

/** What a texture's alpha holds, as far as its updates have shown. Merged from every update, so it can only grow less certain. */
struct AlphaFacts {
    bool  known = false;      /**< False for surfaces and anything copied into, whose pixels are never seen. */
    bool  has_zero = false;   /**< Some texel is fully clear. */
    bool  has_black = false;  /**< Some texel is black, which black_is_clear can make clear. */
    float min_nonzero = 1.0f; /**< The faintest texel that isn't clear. */
};

/** What RGBA8 pixels' alpha holds. */
AlphaFacts ScanAlpha(std::span<const std::uint8_t> pixels);

/** Facts covering what both say. */
void Merge(AlphaFacts &into, const AlphaFacts &from);

/** What a draw is, beyond its material. */
struct ClassInput {
    const Material   *material = nullptr;
    bool              flat = false;        /**< A 2D draw. */
    Layer2D           layer = Layer2D::World;
    bool              over_the_window = false;
    float             min_vertex_alpha = 1.0f; /**< The least alpha its vertices bring, opacity included, held to what the shader holds it to. */
    const AlphaFacts *texture = nullptr;       /**< Its texture's alpha, or null when untextured. */
    bool              texture_has_alpha = true; /**< False when the texture has no alpha of its own, so missing_alpha stands in. */
};

/** Which rule classed a draw. */
enum class ClassRule : std::uint8_t {
    ShadowVolume,
    Interface2D,
    Screen2D,
    IgnoresDepth,
    WritesNoColour,
    EffectBlend,
    KeepsNothing,
    WritesNoDepth,
    OpaqueBlend,
    OpaqueTested,
    UnseenBlack,
    UnseenTexture,
    SoftEdges,
    PartAlphaTexture,
    PartAlphaVertices,
    ClearKept,
    CutoutSolid,
    SolidBlended,
    Count,
};

/** A rule in words, for reports. Lives as long as the program. */
const char *RuleText(ClassRule rule);

/** A draw's class, and the rule that gave it. */
struct Classed {
    DrawClass draw_class = DrawClass::Transparent;
    ClassRule rule = ClassRule::PartAlphaTexture;
};

/**
 * Classes a draw from what it is alone, never from where it falls in the game's order. Where a rule can't be sure, the class keeps today's order: a draw
 * is only opaque or cutout if its alpha can never let anything show through, or leave depth written where nothing was drawn.
 */
Classed Classify(const ClassInput &input);

} // namespace noktus
