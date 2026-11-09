#version 450
#extension GL_GOOGLE_include_directive : require

// SMAA's third pass, the reference's own (third_party/smaa/SMAA.hlsl, Jimenez et al., MIT: see CREDITS.md): each pixel blended with the neighbour across
// its edge by its weight. Alpha is kept as drawn, and pixels whose history counts for nothing (the 2D pictures over the frame) are as drawn.

layout(set = 0, binding = 0) uniform sampler2D colour;  // the screen, filtered
layout(set = 0, binding = 1) uniform sampler2D weights; // filtered
layout(set = 0, binding = 2) uniform sampler2D reactive;

#include "smaa_settings.glsl"
#include "SMAA.hlsl"

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;

void main() {
    const vec4 drawn = texelFetch(colour, ivec2(gl_FragCoord.xy), 0);
    if (texelFetch(reactive, ivec2(gl_FragCoord.xy), 0).r >= 1.0) {
        out_color = drawn;
        return;
    }
    vec4 offset;
    SMAANeighborhoodBlendingVS(v_uv, offset);
    out_color = vec4(SMAANeighborhoodBlendingPS(v_uv, offset, colour, weights).rgb, drawn.a);
}
