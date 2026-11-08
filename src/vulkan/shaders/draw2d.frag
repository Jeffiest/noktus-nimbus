#version 450

layout(set = 0, binding = 0) uniform sampler2D albedo;

layout(push_constant) uniform Surface {
    vec4 fog_color;
    float missing_alpha;
    float alpha_reference;
    uint flags;
    uint alpha_test;
    vec4 class_color; // its class's colour, alpha 1, when showing classes
} surface;

const uint kTextured = 1u;
const uint kNoTextureAlpha = 2u; // the texture's alpha doesn't count: missing_alpha stands in
const uint kBlackIsClear = 4u;
const uint kFog = 8u;
const uint kSolidAlpha = 16u; // drawn into the interface's target, where an opaque draw covers what's under it whole

layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_color;
layout(location = 2) noperspective in float v_fog;

layout(location = 0) out vec4 out_color;

bool Passes(float alpha) {
    switch (surface.alpha_test) {
        case 1u: return false;
        case 2u: return alpha < surface.alpha_reference;
        case 3u: return alpha <= surface.alpha_reference;
        case 4u: return alpha == surface.alpha_reference;
        case 5u: return alpha >= surface.alpha_reference;
        case 6u: return alpha > surface.alpha_reference;
        case 7u: return alpha != surface.alpha_reference;
    }
    return true;
}

void main() {
    vec4 color = v_color;
    if ((surface.flags & kTextured) != 0u) {
        vec4 texel = texture(albedo, v_uv);
        if ((surface.flags & kNoTextureAlpha) != 0u) {
            bool black = texel.r + texel.g + texel.b == 0.0;
            texel.a = (surface.flags & kBlackIsClear) != 0u && black ? 0.0 : surface.missing_alpha;
        }
        color *= texel;
    }
    if (!Passes(color.a)) {
        discard;
    }
    if (surface.class_color.a > 0.0) {
        out_color = vec4(surface.class_color.rgb, (surface.flags & kSolidAlpha) != 0u ? 1.0 : clamp(color.a, 0.0, 1.0));
        return;
    }
    if ((surface.flags & kFog) != 0u) {
        color.rgb = mix(surface.fog_color.rgb, color.rgb, v_fog);
    }
    // As an 8-bit target would, which is what everything drawn here was made for: colours and alpha run to nearly 2, and past 1 they'd
    // change how a blend works, not just how bright it is. Goes when the scene goes linear.
    out_color = clamp(color, 0.0, 1.0);
    if ((surface.flags & kSolidAlpha) != 0u) {
        out_color.a = 1.0;
    }
}
