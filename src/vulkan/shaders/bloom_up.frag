#version 450
#extension GL_GOOGLE_include_directive : require

// Bloom, then: each level of the pyramid, from the smallest, spread by a three by three tent and added to the level above it, and the largest added to the
// screen at the bloom's strength. Each level adds a wider spread, so light falls off from what's bright as it does through a lens.

#include "bloom.glsl"

layout(set = 0, binding = 0) uniform sampler2D source;

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;

void main() {
    const vec2 t = 1.0 / vec2(textureSize(source, 0));
    vec3       sum = texture(source, v_uv).rgb * 4.0;
    sum += (texture(source, v_uv + vec2(-t.x, 0.0)).rgb + texture(source, v_uv + vec2(t.x, 0.0)).rgb + texture(source, v_uv + vec2(0.0, -t.y)).rgb +
            texture(source, v_uv + vec2(0.0, t.y)).rgb) * 2.0;
    sum += texture(source, v_uv - t).rgb + texture(source, v_uv + t).rgb + texture(source, v_uv + vec2(-t.x, t.y)).rgb + texture(source, v_uv + vec2(t.x, -t.y)).rgb;
    out_color = vec4(sum / 16.0 * bloom_.strength, 1.0);
}
