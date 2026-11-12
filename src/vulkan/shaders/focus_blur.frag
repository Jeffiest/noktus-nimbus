#version 450
#extension GL_GOOGLE_include_directive : require

// Depth of field, then: the weighted half-size picture blurred one way, across or down, by a Gaussian whose deviation, in its texels, is the length of
// extra.zw.

#include "focus.glsl"

layout(set = 0, binding = 0) uniform sampler2D weighted;

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;

void main() {
    const vec2  texel = 1.0 / vec2(textureSize(weighted, 0));
    // The weights, truncated, have a deviation of 1.689 taps apart (kFocusTapsDeviation).
    const vec2  step = focus_.extra.zw * texel / 1.689;
    const float weights[5] = float[](0.2270, 0.1945, 0.1216, 0.0540, 0.0162);
    vec4        sum = texture(weighted, v_uv) * weights[0];
    for (int i = 1; i < 5; i++) {
        sum += (texture(weighted, v_uv + step * float(i)) + texture(weighted, v_uv - step * float(i))) * weights[i];
    }
    out_color = sum;
}
