#version 450

// After TAA's resolve, onto the screen: a light sharpen that adapts to contrast, giving back what folding frames together softens without ringing at
// edges that are already sharp. Where the history counted for nothing (reactive), the picture is as drawn and isn't sharpened.

layout(set = 0, binding = 0) uniform sampler2D resolved;
layout(set = 0, binding = 1) uniform sampler2D reactive;

layout(push_constant) uniform Sharpen {
    float strength; // 0 none, 1 the most this allows
} sharpen_;

layout(location = 0) out vec4 out_color;

void main() {
    const ivec2 size = textureSize(resolved, 0);
    const ivec2 here = ivec2(gl_FragCoord.xy);
    const vec4  centre = texelFetch(resolved, here, 0);
    const vec3  up = texelFetch(resolved, clamp(here + ivec2(0, -1), ivec2(0), size - 1), 0).rgb;
    const vec3  down = texelFetch(resolved, clamp(here + ivec2(0, 1), ivec2(0), size - 1), 0).rgb;
    const vec3  left = texelFetch(resolved, clamp(here + ivec2(-1, 0), ivec2(0), size - 1), 0).rgb;
    const vec3  right = texelFetch(resolved, clamp(here + ivec2(1, 0), ivec2(0), size - 1), 0).rgb;
    const vec3  low = min(centre.rgb, min(min(up, down), min(left, right)));
    const vec3  high = max(centre.rgb, max(max(up, down), max(left, right)));
    // How much room each channel has before it would leave what's around it: none at a hard edge, most in gentle detail.
    const vec3  room = sqrt(clamp(min(low, max(vec3(1.0), high) - high) / max(high, vec3(1e-5)), 0.0, 1.0));
    const vec3  weight = -room * (0.2 * sharpen_.strength);
    const vec3  sharpened = clamp((centre.rgb + (up + down + left + right) * weight) / (1.0 + 4.0 * weight), low, high);
    const float react = texelFetch(reactive, here, 0).r;
    out_color = vec4(mix(sharpened, centre.rgb, react), centre.a);
}
