#pragma once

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

enum class Filter : std::uint8_t { Nearest, Linear };

enum class Wrap : std::uint8_t { Clamp, Repeat };

/** How a surface looks. Nothing here says how any hardware once drew it. */
struct Material {
    TextureId albedo = TextureId::None;
    Filter    filter = Filter::Linear;
    Wrap      wrap_u = Wrap::Clamp;
    Wrap      wrap_v = Wrap::Clamp;

    Blend blend = Blend::Opaque;
    float blend_factor = 1.0f;
    float alpha_cutoff = 0.0f; /**< Above zero, drops what's less opaque than this. */

    DepthTest depth_test = DepthTest::NearerOrEqual;
    bool      depth_write = true;
    Cull      cull = Cull::None;

    bool  lit = true;       /**< Off, the surface shows its colour whatever the light. */
    bool  fogged = true;    /**< Off, fog leaves it alone. */
    Color tint;             /**< Multiplies the surface. */
    Color emissive = {0.0f, 0.0f, 0.0f, 0.0f}; /**< Light of its own. */
};

} // namespace noktus
