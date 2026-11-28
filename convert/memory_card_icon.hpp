#pragma once

// A PS2 memory card icon (.ico) as glTF. The icon holds its shapes' vertices (fixed point, 4096 a unit), normals, texture coordinates and
// colours, an animation between its shapes, and a 128x128 picture of 15-bit colours, run-length coded when its flags say so. The first
// shape is drawn; the others become morph targets, with the animation's keys in the mesh's extras.

#include <span>
#include <string>

#include "gltf_builder.hpp"

namespace noktus::convert {

/** The icon as glTF, its picture referred to by `image_uri`; a Failure if it isn't one. The picture itself isn't made. */
GltfDocument MemoryCardIcon(std::span<const unsigned char> data, const std::string &image_uri);

} // namespace noktus::convert
