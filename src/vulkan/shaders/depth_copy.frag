#version 450

// The scene's depth, drawn at the picture's size, carried to a depth of another size: each pixel takes the depth of the texel under its middle.

layout(set = 0, binding = 0) uniform sampler2D depth; // the scene's, attached to nothing meanwhile

layout(location = 0) in vec2 v_uv;

void main() {
    gl_FragDepth = texture(depth, v_uv).r;
}
