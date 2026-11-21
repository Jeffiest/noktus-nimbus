#version 450

// A shadow caster drawn into one cascade of the sun's shadow map: its depth along the sun's light alone, and what a cutout's alpha needs.

layout(location = 0) in vec3 a_position;
layout(location = 2) in vec2 a_uv;
layout(location = 3) in vec4 a_color;

layout(push_constant) uniform Caster {
    mat4  clip;            // object to the cascade's clip space
    float alpha_reference; // a cutout's: below it, nothing is cast
    uint  flags;
    float missing_alpha;
    float opacity;
    vec4  cut; // the object's points p with dot(cut, (p, 1)) > 0 cast nothing (MeshDraw::cast_height); zero, all cast
} caster;

#ifdef CUT
out gl_PerVertex {
    vec4  gl_Position;
    float gl_ClipDistance[1];
};
#endif

layout(location = 0) out vec2 v_uv;
layout(location = 1) out float v_alpha;

const uint kVertexAlpha = 2u;

void main() {
    gl_Position = caster.clip * vec4(a_position, 1.0);
#ifdef CUT
    gl_ClipDistance[0] = -dot(caster.cut, vec4(a_position, 1.0));
#endif
    v_uv = a_uv;
    v_alpha = (caster.flags & kVertexAlpha) != 0u ? a_color.a : 1.0;
}
