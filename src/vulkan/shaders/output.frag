#version 450

// What the display gets: everything that's done to a finished picture for it goes here.

layout(set = 0, binding = 0) uniform sampler2D picture;

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;

void main() {
    out_color = texture(picture, v_uv);
}
