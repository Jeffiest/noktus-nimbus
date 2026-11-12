#version 450
#extension GL_GOOGLE_include_directive : require

// Depth of field, then: the weighted half-size picture blurred one way, run across and down twice, a Gaussian reaching a sixtieth of the picture's height
// either side each time, about a fortieth in all: as far as the game's quarter-size far blur spread, and the same at any size.

#include "focus.glsl"

layout(set = 0, binding = 0) uniform sampler2D weighted;

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;

void main() {
    const vec2  texel = 1.0 / vec2(textureSize(weighted, 0));
    const float reach = float(textureSize(weighted, 0).y) / 60.0; // in half-size texels, either side
    const vec2  step = focus_.extra.zw * texel * reach / 4.0;
    const float weights[5] = float[](0.2270, 0.1945, 0.1216, 0.0540, 0.0162);
    vec4        sum = texture(weighted, v_uv) * weights[0];
    for (int i = 1; i < 5; i++) {
        sum += (texture(weighted, v_uv + step * float(i)) + texture(weighted, v_uv - step * float(i))) * weights[i];
    }
    out_color = sum;
}
