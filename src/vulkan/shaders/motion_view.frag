#version 450

// VulkanHost::motion_view's picture, laid over the screen in two draws: motion as colour, then reactive over it in magenta, by how much.
// Direction is hue and length brightness, full at a hundredth of the picture, as tools/harness/motion.py draws it.

layout(set = 0, binding = 0) uniform sampler2D image; // motion, then reactive

layout(push_constant) uniform View {
    float reactive; // above 0, the image is reactive
} view_;

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;

void main() {
    const vec4 texel = texture(image, v_uv);
    if (view_.reactive > 0.0) {
        out_color = vec4(1.0, 0.0, 1.0, texel.r);
        return;
    }
    const float strength = clamp(length(texel.xy) / 0.01, 0.0, 1.0);
    if (strength == 0.0) {
        out_color = vec4(0.0, 0.0, 0.0, 1.0); // atan has no answer for no move
        return;
    }
    const float angle = fract(atan(texel.y, texel.x) / 6.28318530718);
    const vec3  hue = clamp(vec3(abs(angle * 6.0 - 3.0) - 1.0, 2.0 - abs(angle * 6.0 - 2.0), 2.0 - abs(angle * 6.0 - 4.0)), 0.0, 1.0);
    out_color = vec4(hue * strength, 1.0);
}
