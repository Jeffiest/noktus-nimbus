#version 450

// The interface's own target, laid over the scene: its colour is already weighted by alpha, and its alpha says how much of the scene it covers.

layout(set = 0, binding = 0) uniform sampler2D layer;

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;

void main() {
    out_color = texture(layer, v_uv);
}
