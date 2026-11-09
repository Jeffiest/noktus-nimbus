#version 450
#extension GL_GOOGLE_include_directive : require

// SMAA's first pass: where the colour steps between neighbours, written as edges to the left and above. After SMAAColorEdgeDetectionPS in
// third_party/smaa/SMAA.hlsl (Jimenez et al., MIT: see CREDITS.md), with its threshold predicated on depth as the reference's predication does, but by how
// much the depth changes in proportion: reversed depth goes as one over distance, so a fixed difference would find far edges nowhere. Where depth steps,
// the threshold is the preset's; elsewhere, over a texture's detail, it's raised, so painted lines aren't taken for edges and blurred. Pixels whose history
// counts for nothing (reactive, the 2D pictures over the frame) have no edges, nor have their borders, so they stay as drawn and nothing next to them takes
// their colour.

layout(set = 0, binding = 0) uniform sampler2D colour;   // the screen, sampled by point
layout(set = 0, binding = 1) uniform sampler2D depth;    // reversed: nearer is more
layout(set = 0, binding = 2) uniform sampler2D reactive;

#include "smaa_settings.glsl"

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec2 out_edges;

const float kDepthStep = 0.05;     // a change in depth of this share of it is a step in the geometry
const float kTextureScale = 2.0;   // how much higher the threshold is where there's none
const float kLocalContrast = 2.0;  // SMAA_LOCAL_CONTRAST_ADAPTATION_FACTOR

float Step(vec3 a, vec3 b) {
    const vec3 t = abs(a - b);
    return max(max(t.r, t.g), t.b);
}

float DepthStep(float a, float b) {
    return abs(a - b) / max(max(a, b), 1e-6);
}

vec3 At(vec2 uv) {
    return textureLod(colour, uv, 0.0).rgb;
}

void main() {
    out_edges = vec2(0.0);
    if (textureLod(reactive, v_uv, 0.0).r >= 1.0) {
        return;
    }
    const vec4 near = fma(SMAA_RT_METRICS.xyxy, vec4(-1.0, 0.0, 0.0, -1.0), v_uv.xyxy); // left, top
    const vec4 far = fma(SMAA_RT_METRICS.xyxy, vec4(1.0, 0.0, 0.0, 1.0), v_uv.xyxy);   // right, bottom
    const vec4 further = fma(SMAA_RT_METRICS.xyxy, vec4(-2.0, 0.0, 0.0, -2.0), v_uv.xyxy);

    vec2 threshold = vec2(SMAA_THRESHOLD * kTextureScale);
    if (smaa_.use_depth > 0.0) {
        const float here = textureLod(depth, v_uv, 0.0).r;
        const vec2  geometry = step(kDepthStep, vec2(DepthStep(here, textureLod(depth, near.xy, 0.0).r), DepthStep(here, textureLod(depth, near.zw, 0.0).r)));
        threshold = mix(threshold, vec2(SMAA_THRESHOLD), geometry);
    }

    const vec3 c = At(v_uv);
    const vec3 left = At(near.xy);
    const vec3 top = At(near.zw);
    vec4       delta;
    delta.x = Step(c, left);
    delta.y = Step(c, top);
    vec2 edges = step(threshold, delta.xy);
    if (dot(edges, vec2(1.0)) == 0.0) {
        return;
    }
    delta.z = Step(c, At(far.xy));
    delta.w = Step(c, At(far.zw));
    vec2 most = max(delta.xy, delta.zw);
    delta.z = Step(left, At(further.xy));
    delta.w = Step(top, At(further.zw));
    most = max(most, delta.zw);
    // A step much weaker than the strongest beside it is that one's shading, not an edge of its own.
    edges *= step(max(most.x, most.y), kLocalContrast * delta.xy);
    // Nor is the edge of 2D shown as drawn: nothing is blended across it, either way.
    edges *= step(vec2(textureLod(reactive, near.xy, 0.0).r, textureLod(reactive, near.zw, 0.0).r), vec2(0.999));
    out_edges = edges;
}
