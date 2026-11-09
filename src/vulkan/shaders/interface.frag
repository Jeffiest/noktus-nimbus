#version 450

// The interface's own target, laid over the scene: its colour is already weighted by alpha, and its alpha says how much of the scene it covers.

layout(set = 0, binding = 0) uniform sampler2D layer;

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;
#ifdef MOTION
// Where the interface covers the scene, the scene's history doesn't count: it's to stay sharp.
layout(location = 1) out vec2 out_motion;
layout(location = 2) out float out_reactive;
#endif

void main() {
    out_color = texture(layer, v_uv);
#ifdef MOTION
    out_motion = vec2(0.0);
    out_reactive = clamp(out_color.a, 0.0, 1.0);
#endif
}
