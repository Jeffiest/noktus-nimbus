#version 450

// A glow's bright heart (Glow): light past white at its middle, easing softly to nothing at its edge, into the frame's glows, which Bloom adds to its
// first level so the pyramid spreads them round about. Hidden, a pixel at a time, where the scene stands nearer the eye than the glow's front, as the
// game's halo was by its depth test.

layout(push_constant) uniform Glow {
    vec4 unproject_w; // the scene projection's inverse, its last row: (ndc x, ndc y, depth, 1) to 1 / w
    vec4 place;       // its middle in the screen's 0 to 1, across and down; its radius there, across and down
    vec4 color;       // its light at its middle, in linear light; the eye distance (clip w) of its front, nearer than which the scene hides it
} glow_;

layout(set = 0, binding = 0) uniform sampler2D depth; // the scene's, read nearest

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;

void main() {
    const vec2  uv = v_uv;
    const vec2  from = (uv - glow_.place.xy) / glow_.place.zw;
    const float out_ = dot(from, from);
    if (out_ >= 1.0) {
        discard;
    }
    const float d = textureLod(depth, uv, 0.0).r;
    const float inverse_w = dot(glow_.unproject_w, vec4(uv * 2.0 - 1.0, d, 1.0));
    if (d > 0.0 && inverse_w > 1e-6 && 1.0 / inverse_w < glow_.color.w) {
        discard;
    }
    const float soft = 1.0 - out_;
    const float weight = soft * soft * soft;
    out_color = vec4(glow_.color.rgb * weight, 1.0);
}
