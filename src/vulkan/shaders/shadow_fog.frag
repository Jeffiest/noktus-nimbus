#version 450

// Where the shadow volumes left their mark, the game darkens the screen by one amount, whatever the distance, after the world's fog: so a shadow far
// into the fog stays as dark as one at the player's feet. This darkens by that amount times how clear of fog the surface there is, from the scene's
// depth and the fog the world was drawn with, so shadows fade into the fog with what they fall on. Stencil-tested as the game's darkening is.

layout(set = 0, binding = 0) uniform sampler2D depth; // the scene's, read while attached read-only

layout(push_constant) uniform ShadowFog {
    vec4  unproject_w; // the projection's inverse, its last row: (ndc x, ndc y, depth, 1) to 1 / w
    vec4  fog;         // offset + scale / w, held between minimum and maximum, in 0 to 255: 255 is clear
    vec2  pixel;       // one over the target's size
    float darkness;    // what the game darkens by: its alpha
} shadow_;

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;

void main() {
    const vec2  uv = gl_FragCoord.xy * shadow_.pixel;
    const float inverse_w = dot(shadow_.unproject_w, vec4(uv * 2.0 - 1.0, texture(depth, uv).r, 1.0));
    const float clear = inverse_w > 0.0 ? clamp(shadow_.fog.x + shadow_.fog.y * inverse_w, shadow_.fog.z, shadow_.fog.w) / 255.0 : 0.0;
    out_color = vec4(0.0, 0.0, 0.0, shadow_.darkness * clear);
}
