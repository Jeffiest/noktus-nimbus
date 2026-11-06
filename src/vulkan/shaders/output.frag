#version 450

// What the display gets: everything that's done to a finished picture for it goes here.

layout(set = 0, binding = 0) uniform sampler2D picture;

layout(push_constant) uniform Output {
    float step; // between one displayable level and the next, or 0 for an image that needs no dithering
} output_;

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;

// Interleaved gradient noise: even, and it doesn't move, since noise that crawls shows more than the banding it hides.
float Noise(vec2 pixel) {
    return fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
}

void main() {
    vec4 color = texture(picture, v_uv);
    // Well under half a step either way: a colour that reaches here exactly displayable can't round to another, so untouched art and true black stay as they are, and only what falls
    // between levels spreads across the two. A value within a sixth of a step of a level doesn't reach the next, so banding is softened, not removed. The rest of the half step is
    // room for a level's rounding in the scene's float, and for how a driver rounds to 8 bits, which the spec leaves it some choice in.
    color.rgb += (Noise(gl_FragCoord.xy) - 0.5) * 0.68 * output_.step;
    out_color = color;
}
