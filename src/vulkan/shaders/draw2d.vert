#version 450

layout(location = 0) in vec3 position; // clip space, with depth
layout(location = 1) in vec2 uv;
layout(location = 2) in vec4 color;
layout(location = 3) in float fog;
#ifdef MOTION
layout(location = 4) in vec3 previous_position; // where the frame before drew it: the same place, but for a sprite in a scene the camera moved
#endif

#ifdef MOTION
// TAA's jitter for this draw, in clip space per w: none for what isn't in the world. After the fragment shader's constants.
layout(push_constant) uniform Jitter {
    layout(offset = 80) vec2 offset;
} jitter_;
#endif

layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_color;
layout(location = 2) noperspective out float v_fog;
#ifdef MOTION
layout(location = 3) out vec4 v_current;
layout(location = 4) out vec4 v_previous;
#endif

void main() {
    gl_Position = vec4(position, 1.0);
#ifdef MOTION
    v_current = gl_Position;
    v_previous = vec4(previous_position, 1.0);
    gl_Position.xy += jitter_.offset; // after motion takes its place, so motion stays unjittered
#endif
    v_uv = uv;
    v_color = color;
    v_fog = fog;
}
