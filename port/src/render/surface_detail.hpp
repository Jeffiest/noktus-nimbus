#pragma once

/**
 * @file
 * The surface-detail prototype (the owner, 2026-12-01: two ways compared side by side on one town before either is chosen): with
 * DC_SURFACE_DETAIL naming a folder, its surface_detail.json gives game textures a normal map, which Noktus tilts their lit surfaces by
 * (noktus::MeshDraw::detail_normal). Without it, nothing changes. Not for players: a chosen way becomes the materials' own normal maps.
 *
 * surface_detail.json: {"textures": {"<game texture name>": {"normal": "<PNG in the folder>", "strength": 1.0, "tiles": 1.0}}}
 */

#include <string>
#include <string_view>

namespace dc::render::surface_detail {

struct Detail {
    std::string normal;           /**< The normal map's PNG, its path whole. */
    float       strength = 1.0f;  /**< How far its tilt goes: 0 flat, 1 as the map says. */
    float       tiles = 1.0f;     /**< How many times it repeats over the texture's own uvs. */
};

/** A game texture's detail, by its name; null without one or without DC_SURFACE_DETAIL. */
const Detail *Find(std::string_view texture);

/** Around a surface's draw: its detail, which the draw hands Noktus. Restored after. */
class Scope {
public:
    explicit Scope(const Detail *detail);
    ~Scope();
    Scope(const Scope &) = delete;
    Scope &operator=(const Scope &) = delete;

private:
    const Detail *previous;
};

/** The detail of the surface being drawn (Scope), if any. */
const Detail *Current();

} // namespace dc::render::surface_detail
