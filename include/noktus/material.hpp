#pragma once

#include <optional>

#include "noktus/types.hpp"

namespace noktus {

/** How a surface combines with what's already drawn. */
enum class Blend : std::uint8_t {
    Opaque,      /**< Replaces it. */
    Alpha,       /**< Mixes by the surface's alpha. */
    Additive,    /**< Adds, scaled by the surface's alpha. */
    AddFixed,    /**< Adds, scaled by Material::blend_factor. */
    Subtractive, /**< Takes away, scaled by the surface's alpha. */
    Darken,      /**< Keeps what's there, less the surface's alpha, and adds nothing. */
    Screen,      /**< Adds the surface whole, over what's there scaled by the surface's alpha. */
    AlphaOnly,   /**< Writes alpha alone, leaving colour. */
};

enum class DepthTest : std::uint8_t { Always, Never, NearerOrEqual, Nearer };

enum class Cull : std::uint8_t { None, Back, Front };

/** Keeps what passes against Material::alpha_reference. Always keeps everything. */
enum class AlphaTest : std::uint8_t { Always, Never, Less, LessOrEqual, Equal, GreaterOrEqual, Greater, NotEqual };

/** A surface's part in shadow volumes. */
enum class ShadowVolume : std::uint8_t {
    None,
    Enter,    /**< Marks what it covers as one volume deeper. */
    Leave,    /**< Marks what it covers as one volume shallower. */
    InShadow, /**< Draws only where something is marked. */
};

enum class Filter : std::uint8_t { Nearest, Linear };

enum class Wrap : std::uint8_t { Clamp, Repeat };

/** How a surface looks. Nothing here says how any hardware once drew it. */
struct Material {
    TextureId albedo = TextureId::None;
    Filter    filter = Filter::Linear;
    Wrap      wrap_u = Wrap::Clamp;
    Wrap      wrap_v = Wrap::Clamp;

    Blend     blend = Blend::Opaque;
    float     blend_factor = 1.0f;
    AlphaTest alpha_test = AlphaTest::Always;
    float     alpha_reference = 0.0f;

    // A texture with no alpha of its own is this opaque, and black in it can count as clear.
    float missing_alpha = 1.0f;
    bool  black_is_clear = true;
    bool  ignore_texture_alpha = false;

    DepthTest depth_test = DepthTest::NearerOrEqual;
    bool      depth_write = true;
    Cull      cull = Cull::None;

    bool  lit = true;                          /**< Off, the surface shows its colour whatever the light. */
    bool  fogged = true;                       /**< Off, fog leaves it alone. */
    Color fog_color;                           /**< The fog this surface sits in. */
    Color tint;                                /**< Multiplies the surface. */
    Color emissive = {0.0f, 0.0f, 0.0f, 0.0f}; /**< Light of its own, as a share of the surface as drawn: that much more of it is added, in linear light only
                                                    (VulkanHost::linear), so that it can pass white and bloom. 0 is none. */

    bool                writes_color = true;
    ShadowVolume        shadow_volume = ShadowVolume::None;
    std::optional<Rect> clip; /**< Draws nothing outside this. */
};

} // namespace noktus
