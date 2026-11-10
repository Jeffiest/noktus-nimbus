#version 450
#extension GL_GOOGLE_include_directive : require

// SMAA T2x's resolve, after SMAAResolvePS in third_party/smaa/SMAA.hlsl (Jimenez et al., MIT: see CREDITS.md): this frame's SMAA, jittered one way,
// blended half and half with the frame before's, jittered the other, carried along motion. The reference attenuates the frame before by velocity kept in
// alpha, which Noktus keeps for the picture; here it's held inside this frame's neighbourhood instead, as TAA's is, so a disocclusion can't leave a ghost.
// Onto the screen.

layout(set = 0, binding = 0) uniform sampler2D current;  // this frame's SMAA, filtered
layout(set = 0, binding = 1) uniform sampler2D previous; // the frame before's SMAA, filtered
layout(set = 0, binding = 2) uniform sampler2D motion;   // where each pixel was, less where it is, in fractions of the picture
layout(set = 0, binding = 3) uniform sampler2D reactive;
layout(set = 0, binding = 4) uniform sampler2D depth;    // reversed: nearer is more

#include "smaa_settings.glsl"

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;

// Catmull-Rom's weights for the four texels about a point, f of the way from the second to the third.
vec4 CatmullRom(float f) {
    return vec4(f * (-0.5 + f * (1.0 - 0.5 * f)), 1.0 + f * f * (-2.5 + 1.5 * f), f * (0.5 + f * (2.0 - 1.5 * f)), f * f * (-0.5 + 0.5 * f));
}

// Filtered by hand with Catmull-Rom, which keeps detail a quarter pixel's move would blur, leaving out texels of 2D fixed on the screen (this frame's
// reactive 1), so none of it spreads into what's around it. The frame before's 2D stood where this frame's does. With any left out, what's left of
// Catmull-Rom's weights, some negative, could sum to almost nothing, so its positive weights alone are taken then.
vec3 Lined(sampler2D image, vec2 uv) {
    const vec2  position = uv * vec2(textureSize(image, 0)) - 0.5;
    const ivec2 corner = ivec2(floor(position)) - 1;
    const vec2  f = position - floor(position);
    const vec4  across = CatmullRom(f.x);
    const vec4  down = CatmullRom(f.y);
    const ivec2 last = textureSize(image, 0) - 1;
    vec3        sum = vec3(0.0);
    float       weights = 0.0;
    vec3        positive_sum = vec3(0.0);
    float       positive_weights = 0.0;
    bool        left_out = false;
    for (int y = 0; y < 4; y++) {
        for (int x = 0; x < 4; x++) {
            const ivec2 at = clamp(corner + ivec2(x, y), ivec2(0), last);
            if (texelFetch(reactive, at, 0).r >= 1.0) {
                left_out = true;
                continue;
            }
            const float weight = across[x] * down[y];
            const vec3  texel = texelFetch(image, at, 0).rgb;
            sum += texel * weight;
            weights += weight;
            positive_sum += texel * max(weight, 0.0);
            positive_weights += max(weight, 0.0);
        }
    }
    if (!left_out) {
        return max(sum / weights, vec3(0.0));
    }
    return positive_weights > 1e-5 ? positive_sum / positive_weights : texelFetch(image, clamp(ivec2(position + 0.5), ivec2(0), last), 0).rgb;
}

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
    const float react = texelFetch(reactive, here, 0).r;
    // 2D fixed on the screen, unjittered, is shown exactly as drawn (reactive 1 is its alone).
    if (react >= 1.0) {
        out_color = now;
        return;
    }
    // Each frame lined up before the two are blended, its jitter taken out, or the picture would shake between the two from frame to frame.
    const vec3 steady = clamp(Lined(current, v_uv + smaa_.jitter), low, high); // held in what's there, so the filter can't ring
    const vec2 was = v_uv + texelFetch(motion, nearest_at, 0).xy;
    if (smaa_.restart > 0.0 || any(lessThan(was, vec2(0.0))) || any(greaterThan(was, vec2(1.0)))) {
        out_color = vec4(steady, now.a);
        return;
    }
    const vec3 before = clamp(Lined(previous, was + smaa_.previous_jitter), low, high);
    out_color = vec4(mix(steady, before, 0.5 * (1.0 - react)), now.a);
}
