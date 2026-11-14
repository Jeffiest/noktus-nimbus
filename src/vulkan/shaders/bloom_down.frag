#version 450
#extension GL_GOOGLE_include_directive : require

// Bloom, first: a level of the pyramid at half the size of the one before, by thirteen taps (Jimenez, "Next Generation Post Processing in Call of Duty:
// Advanced Warfare", 2014). From the screen, it keeps only light past the threshold, and weights each group of taps by one over its brightness, the
// weights normalised, so that a single bright pixel doesn't flicker as it moves while an even area keeps all its light.

#include "bloom.glsl"
#include "colour.glsl"

layout(set = 0, binding = 0) uniform sampler2D source;

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;

float Brightness(vec3 color) {
    return dot(color, vec3(0.2126, 0.7152, 0.0722));
}

vec3 Tap(vec2 uv) {
    // Nothing past half float's range, nor NaN, reaches the pyramid, where blurring would spread it.
    vec3 color;
    if (bloom_.first > 1.5) {
        // The screen holds the display's encoding for the game's blends: its four nearest pixels decoded, then mixed, as filtering would in light.
        // Filtered encoded and decoded after, a bright pixel beside dark ones gives up most of its light, and a small light hardly blooms.
        const vec2  size = vec2(textureSize(source, 0));
        const vec2  at = uv * size - 0.5;
        const ivec2 corner = ivec2(floor(at));
        const vec2  f = at - vec2(corner);
        const ivec2 most = ivec2(size) - 1;
        const vec3  a = Decode(texelFetch(source, clamp(corner, ivec2(0), most), 0).rgb);
        const vec3  b = Decode(texelFetch(source, clamp(corner + ivec2(1, 0), ivec2(0), most), 0).rgb);
        const vec3  c = Decode(texelFetch(source, clamp(corner + ivec2(0, 1), ivec2(0), most), 0).rgb);
        const vec3  d = Decode(texelFetch(source, clamp(corner + ivec2(1, 1), ivec2(0), most), 0).rgb);
        color = mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
    } else {
        color = texture(source, uv).rgb;
    }
    return mix(clamp(color, vec3(0.0), vec3(1024.0)), vec3(0.0), isnan(color));
}

vec3 Picked(vec3 color) {
    const float peak = max(color.r, max(color.g, color.b));
    float       soft = clamp(peak - bloom_.threshold + bloom_.knee, 0.0, 2.0 * bloom_.knee);
    soft = soft * soft / (4.0 * bloom_.knee + 1e-5);
    return color * max(soft, peak - bloom_.threshold) / max(peak, 1e-5);
}

// A group of four taps: its light, weighted, with the weight in alpha. The first level weights by one over its brightness too.
vec4 Group(vec3 a, vec3 b, vec3 c, vec3 d, float weight) {
    const vec3 mean = (a + b + c + d) * 0.25;
    if (bloom_.first == 0.0) {
        return vec4(mean, 1.0) * weight;
    }
    const vec3  picked = Picked(mean);
    const float damped = weight / (1.0 + Brightness(picked));
    return vec4(picked, 1.0) * damped;
}

void main() {
    const vec2 t = 1.0 / vec2(textureSize(source, 0));
    const vec3 a = Tap(v_uv + t * vec2(-2.0, -2.0));
    const vec3 b = Tap(v_uv + t * vec2(0.0, -2.0));
    const vec3 c = Tap(v_uv + t * vec2(2.0, -2.0));
    const vec3 d = Tap(v_uv + t * vec2(-1.0, -1.0));
    const vec3 e = Tap(v_uv + t * vec2(1.0, -1.0));
    const vec3 f = Tap(v_uv + t * vec2(-2.0, 0.0));
    const vec3 g = Tap(v_uv);
    const vec3 h = Tap(v_uv + t * vec2(2.0, 0.0));
    const vec3 i = Tap(v_uv + t * vec2(-1.0, 1.0));
    const vec3 j = Tap(v_uv + t * vec2(1.0, 1.0));
    const vec3 k = Tap(v_uv + t * vec2(-2.0, 2.0));
    const vec3 l = Tap(v_uv + t * vec2(0.0, 2.0));
    const vec3 m = Tap(v_uv + t * vec2(2.0, 2.0));
    const vec4 sum = Group(d, e, i, j, 0.5) + Group(a, b, f, g, 0.125) + Group(b, c, g, h, 0.125) + Group(f, g, k, l, 0.125) + Group(g, h, l, m, 0.125);
    out_color = vec4(sum.rgb / max(sum.a, 1e-6), 1.0);
}
