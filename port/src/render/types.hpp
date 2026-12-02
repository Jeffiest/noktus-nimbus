#pragma once

#include <array>
#include <cstdint>

#include "gfx/gfx.hpp"

// The renderer's types and constants as game code names them, so that game code says nothing of which renderer is behind them. The calls it makes
// are in render/renderer_calls.hpp and render/passes.hpp. tools/check_boundary.sh keeps game code to these.

namespace dc::render {

/** A skinned mesh's vertex: which of its joints move it, and by how much (up to eight; a weight of 0 for none, what they leave below 1 at rest). */
struct SkinWeights {
    std::array<std::uint16_t, 8> joints{};
    std::array<float, 8>         weights{};
};
/** A 4x4 matrix by columns, as sceVu0FMATRIX holds one. */
using Matrix4 = std::array<float, 16>;
/** One of a skinned mesh's morph targets (MorphMesh) and how much of it a pose takes; a pose weighs two at most, a key and the next. */
struct MorphWeight {
    std::uint32_t target = 0;
    float         weight = 0.0f;
};

using gfx::AspectMode;
using gfx::CompareOp;
using gfx::CullMode;
using gfx::DepthPlanes2D;
using gfx::DepthTest;
using gfx::DisplayListRef;
using gfx::DrawState;
using gfx::Filter;
using gfx::FrameLayout;
using gfx::GsBlend;
using gfx::LogicalMapping;
using gfx::LogicalRect;
using gfx::MeshConstants;
using gfx::MeshTransform;
using gfx::Primitive;
using gfx::Rect;
using gfx::TextureBinding;
using gfx::TextureDesc;
using gfx::TextureFormat;
using gfx::TextureHandle;
using gfx::TextureInfo;
using gfx::UiAnchor;
using gfx::UiAnchorScope;
using gfx::Vertex2D;
using gfx::Vertex3D;
using gfx::Wrap;
using gfx::kMainTarget;
using gfx::kMeshScreenUv;
using gfx::kMeshShadow;
using gfx::kMeshVertexColor;
using gfx::kNullMesh;
using gfx::kNullTexture;
using gfx::kPreviousFrame;

} // namespace dc::render
