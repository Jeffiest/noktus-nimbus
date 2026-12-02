#pragma once

// Surface detail (docs/DECISIONS.md: normal maps worked out from the game's own textures, the owner's choice of 2026-12-01): each picture a
// world model's material uses is read as height, its brightness with the broad painted shading taken away, and its slopes become a normal
// map beside it, which the game tilts the surface's light by. Baked ahead by the model stage, which knows which pictures the world uses.

#include <string_view>
#include <vector>

#include "ktx2.hpp"

namespace noktus::convert {

/**
 * A picture's normal map: the brightness less a wide blur of it (sigma 6 texels, the painted light and shadow), blurred narrowly (0.6), as
 * height; its slopes, steepened sixfold, as each texel's normal, green down the picture (DirectX's, as the game reads it), alpha opaque.
 */
Rgba8 NormalMap(const Rgba8 &picture);

/** A normal map's levels from its own down to one texel, each texel below the mean of the two by two above it, made unit again. */
std::vector<Rgba8> NormalLevels(Rgba8 top);

/** One channel of a picture's texels, rows top first. */
struct Plane {
    std::uint32_t              width = 0;
    std::uint32_t              height = 0;
    std::vector<unsigned char> values;
};

/**
 * A picture's small-scale occlusion: where its height (as NormalMap reads it) lies more than 0.02 below its surroundings' (a blur of 2
 * texels), the creases and the gaps between boards, the ambient light taken down, by four times the depth past that, to no less than 40%.
 * 255 is none. On the PAL disc's world it keeps 97% of the ambient on average, a tenth of the texels losing more than 10%.
 */
Plane OcclusionMap(const Rgba8 &picture);

/** An occlusion map's levels from its own down to one texel, each texel below the mean of the two by two above it. */
std::vector<Plane> OcclusionLevels(Plane top);

/** A plane in BC4: blocks of four by four, each its least and most values and the nearest of the eight between them. */
Bytes EncodeBc4(const Plane &plane);

/** A normal map's red and green in BC5: two BC4 channels a block, x then y. */
Bytes EncodeBc5(const Rgba8 &normal);

/**
 * Whether a model is the world's, by its source alias: towns, their interiors and Georama parts (gedit/), the dungeons' parts and objects
 * (dun/mpd_pack/, dun/d0N/). Not characters, monsters, the player's models, items, effects, menus, the title, nor the opening's sets.
 */
bool WorldModel(std::string_view alias);

} // namespace noktus::convert
