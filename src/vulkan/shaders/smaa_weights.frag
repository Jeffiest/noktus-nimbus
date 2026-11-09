#version 450
#extension GL_GOOGLE_include_directive : require

// SMAA's second pass, the reference's own (third_party/smaa/SMAA.hlsl, Jimenez et al., MIT: see CREDITS.md): along each edge, how far each pixel is from
// its ends and what shape it makes, read from the area table, as how much of each neighbour to blend in. Pixels with no edge stop after one read.

layout(set = 0, binding = 0) uniform sampler2D edges_image; // filtered: the searches read two texels at once
layout(set = 0, binding = 1) uniform sampler2D area;        // filtered
layout(set = 0, binding = 2) uniform sampler2D search;      // by point

#include "smaa_settings.glsl"
#include "SMAA.hlsl"

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_weights;

void main() {
    vec2 pixel;
    vec4 offsets[3];
    SMAABlendingWeightCalculationVS(v_uv, pixel, offsets);
    out_weights = SMAABlendingWeightCalculationPS(v_uv, pixel, offsets, edges_image, area, search, vec4(vec3(smaa_.subsample), 0.0));
}
