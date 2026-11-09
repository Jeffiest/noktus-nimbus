#version 450
#extension GL_GOOGLE_include_directive : require

// SMAA T2x's resolve, after SMAAResolvePS in third_party/smaa/SMAA.hlsl (Jimenez et al., MIT: see CREDITS.md): this frame's SMAA, jittered one way,
// blended half and half with the frame before's, jittered the other, carried along motion. The reference attenuates the frame before by velocity kept in
// alpha, which Noktus keeps for the picture; here it's held inside this frame's neighbourhood instead, as TAA's is, so a disocclusion can't leave a ghost.
// Onto the screen.

layout(set = 0, binding = 0) uniform sampler2D current;  // this frame's SMAA
layout(set = 0, binding = 1) uniform sampler2D previous; // the frame before's SMAA, filtered
layout(set = 0, binding = 2) uniform sampler2D motion;   // where each pixel was, less where it is, in fractions of the picture
layout(set = 0, binding = 3) uniform sampler2D reactive;
layout(set = 0, binding = 4) uniform sampler2D depth;    // reversed: nearer is more

#include "smaa_settings.glsl"

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;

void main() {
    const ivec2 size = textureSize(current, 0);
    const ivec2 here = ivec2(gl_FragCoord.xy);
    const vec4  now = texelFetch(current, here, 0);
    vec3        low = now.rgb;
    vec3        high = now.rgb;
    // The nearest pixel's motion, so an edge carries its object's; ties keep the pixel's own.
    float nearest = smaa_.use_depth > 0.0 ? texelFetch(depth, here, 0).r : 0.0;
    ivec2 nearest_at = here;
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            const ivec2 at = clamp(here + ivec2(x, y), ivec2(0), size - 1);
            const vec3  colour = texelFetch(current, at, 0).rgb;
            low = min(low, colour);
            high = max(high, colour);
            if (smaa_.use_depth > 0.0) {
                const float d = texelFetch(depth, at, 0).r;
                if (d > nearest) {
                    nearest = d;
                    nearest_at = at;
                }
            }
        }
    }
    const vec2  was = v_uv + texelFetch(motion, nearest_at, 0).xy;
    const float react = texelFetch(reactive, here, 0).r;
    if (smaa_.restart > 0.0 || react >= 1.0 || any(lessThan(was, vec2(0.0))) || any(greaterThan(was, vec2(1.0)))) {
        out_color = now;
        return;
    }
    const vec3 before = clamp(textureLod(previous, was, 0.0).rgb, low, high);
    out_color = vec4(mix(now.rgb, before, 0.5 * (1.0 - react)), now.a);
}
