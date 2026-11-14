#version 450

// A shadow caster's depth: a cutout casts only where its alpha passes, by the screen's own rules (leaves, fences, the PS2's black-keyed cutouts); a
// solid one everywhere.

layout(set = 0, binding = 0) uniform sampler2D albedo;

layout(push_constant) uniform Caster {
    mat4  clip;
    float alpha_reference;
    uint  flags;
    float missing_alpha;
    float opacity;
} caster;

layout(location = 0) in vec2 v_uv;
layout(location = 1) in float v_alpha;

const uint kCutout = 1u;
const uint kNoTextureAlpha = 4u; // the texture's alpha doesn't count: missing_alpha stands in
const uint kBlackIsClear = 8u;   // and black texels are clear

void main() {
    if ((caster.flags & kCutout) == 0u) {
        return;
    }
    const vec4 texel = texture(albedo, v_uv);
    float      alpha = texel.a;
    if ((caster.flags & kNoTextureAlpha) != 0u) {
        const bool black = texel.r + texel.g + texel.b == 0.0;
        alpha = (caster.flags & kBlackIsClear) != 0u && black ? 0.0 : caster.missing_alpha;
    }
    if (alpha * v_alpha * caster.opacity < caster.alpha_reference) {
        discard;
    }
}
