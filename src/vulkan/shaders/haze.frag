#version 450
#extension GL_GOOGLE_include_directive : require

// Heat haze: what's behind bent by rising, wavering air, more with distance, its colour untouched. A bend that would reach something nearer than the haze
// begins isn't taken, so near things never smear into the distance, and none reaches past the frame into a letterbox's bars.

#include "focus.glsl"

layout(set = 0, binding = 0) uniform sampler2D scene; // a copy of the screen as drawn so far
layout(set = 0, binding = 1) uniform sampler2D depth;

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;

void main() {
    const vec2  uv = gl_FragCoord.xy / vec2(textureSize(depth, 0));
    const float amount = focus_.bands.z * smoothstep(focus_.bands.x, focus_.bands.y, EyeDistance(uv, texture(depth, uv).r));
    if (amount <= 1e-6) {
        discard;
    }
    const float time = focus_.bands.w;
    // Two waves, rising, each wandering with the other: no repeating stripes, and slow enough to read as air rather than water.
    const float rise = sin(uv.y * 85.0 + time * 5.0 + 2.0 * sin(uv.x * 23.0 + time * 1.3));
    const float sway = cos(uv.x * 61.0 - time * 3.1 + 1.5 * sin(uv.y * 37.0 - time * 0.9));
    const vec2  size = vec2(textureSize(depth, 0));
    vec2        bent = clamp(uv + amount * vec2(rise * size.y / size.x, 0.5 * sway), focus_.extra.xy, focus_.extra.zw);
    if (EyeDistance(bent, texture(depth, bent).r) < focus_.bands.x) {
        bent = uv;
    }
    out_color = vec4(texture(scene, bent).rgb, 1.0);
}
