#version 450
#extension GL_GOOGLE_include_directive : require

// Depth of field, last: the blur laid on the screen by how blurred each pixel is to be, from its own distance. What's in focus stays as drawn.

#include "focus.glsl"

layout(set = 0, binding = 0) uniform sampler2D blurred;
layout(set = 0, binding = 1) uniform sampler2D depth;

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;

void main() {
    const vec2  uv = gl_FragCoord.xy / vec2(textureSize(depth, 0));
    const float weight = Blur(EyeDistance(uv, texture(depth, uv).r));
    const vec4  gathered = texture(blurred, uv);
    if (weight <= 0.0 || gathered.a <= 1e-4) {
        discard;
    }
    out_color = vec4(gathered.rgb / gathered.a, weight);
}
