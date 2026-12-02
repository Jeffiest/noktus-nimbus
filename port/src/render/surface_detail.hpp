#pragma once

/**
 * @file
 * Surface detail (docs/DECISIONS.md: normal maps worked out from the game's own textures, the world only): a texture whose document gives it
 * a normal map and an occlusion map (baked by the converter, convert/surface_detail.hpp) has them drawn with it: the normal tilts its
 * surface's light, the occlusion takes the ambient down in its creases. A pack's picture at a map's path replaces it.
 *
 * The maps go with their texture: read as it's made, gone with it (PortDecodedTexture::surface_maps, NoktusTextureSurfaceMaps). A draw
 * says whether it takes them (Scope); the texture it's drawn with says which.
 */

namespace dc::render::surface_detail {

inline constexpr float kStrength = 0.5f; /**< How far the normal map's tilt goes: 0 flat, 1 as the map says. */
inline constexpr float kTiles = 1.0f;    /**< How many times the maps repeat over the texture's own uvs. */

/** Whether surface detail is drawn: as Options, Quality, Surface Detail says (on by default), and never with DC_SURFACE_DETAIL=0. */
bool On();

/** Around a surface's draw: whether it takes its texture's maps (a lit surface, not one projected onto others). Restored after. */
class Scope {
public:
    explicit Scope(bool wanted);
    ~Scope();
    Scope(const Scope &) = delete;
    Scope &operator=(const Scope &) = delete;

private:
    bool previous;
};

/** Whether the surface being drawn takes its texture's maps (Scope), with surface detail on. */
bool Wanted();

} // namespace dc::render::surface_detail
