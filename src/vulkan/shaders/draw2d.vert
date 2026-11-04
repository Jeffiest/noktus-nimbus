#version 450

layout(location = 0) in vec3 position; // clip space, with depth
layout(location = 1) in vec2 uv;
layout(location = 2) in vec4 color;
layout(location = 3) in float fog;

layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_color;
layout(location = 2) noperspective out float v_fog;

void main() {
    gl_Position = vec4(position, 1.0);
    v_uv = uv;
    v_color = color;
    v_fog = fog;
}
