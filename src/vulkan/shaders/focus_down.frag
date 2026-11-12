#version 450
#extension GL_GOOGLE_include_directive : require

// Depth of field, first: the screen at half size, each colour weighted by how blurred it's to be, so that the blur gathers only what's out of focus and
// nothing sharp in front bleeds into it. Alpha holds the weights.

#include "focus.glsl"

layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D depth;

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;

void main() {
    const ivec2 size = textureSize(scene, 0);
    const ivec2 first = ivec2(gl_FragCoord.xy) * 2;
    vec4        sum = vec4(0.0);
    for (int y = 0; y < 2; y++) {
        for (int x = 0; x < 2; x++) {
            const ivec2 texel = min(first + ivec2(x, y), size - 1);
            const float weight = Blur(EyeDistance((vec2(texel) + 0.5) / vec2(size), texelFetch(depth, texel, 0).r));
            sum += vec4(texelFetch(scene, texel, 0).rgb * weight, weight);
        }
    }
    out_color = sum * 0.25;
}
