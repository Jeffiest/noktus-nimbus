#version 450

// Ambient occlusion's blur: each texel the mean of the 4 by 4 around it, the period of occlusion.frag's pattern, so the pattern is gone; only of texels
// at much its own distance from the eye, so occlusion doesn't bleed across an edge onto what's in front or behind, and on a character only of the
// character's, as a character is darkened only by the world.

layout(push_constant) uniform Blur {
    float tolerance; // how far from a texel's own distance, as a share of it, another still counts (fading to nothing there)
} blur_;

layout(set = 0, binding = 0) uniform sampler2D raw; // occlusion.frag's: r the share reaching, g the eye distance, b a character

layout(location = 0) out vec4 out_color; // the same, smoothed

const float kNothing = 65504.0;

void main() {
    const ivec2 here = ivec2(gl_FragCoord.xy);
    const ivec2 last = textureSize(raw, 0) - 1;
    const vec3  centre = texelFetch(raw, here, 0).rgb;
    if (centre.g >= kNothing) {
        out_color = vec4(1.0, centre.g, 0.0, 1.0);
        return;
    }
    float reaching = 0.0;
    float weights = 0.0;
    for (int y = -2; y < 2; y++) {
        for (int x = -2; x < 2; x++) {
            const vec3  texel = texelFetch(raw, clamp(here + ivec2(x, y), ivec2(0), last), 0).rgb;
            const float weight = (texel.b > 0.5) == (centre.b > 0.5) ? max(1.0 - abs(texel.g - centre.g) / (centre.g * blur_.tolerance), 0.0) : 0.0;
            reaching += texel.r * weight;
            weights += weight;
        }
    }
    out_color = vec4(weights > 0.0 ? reaching / weights : centre.r, centre.g, centre.b, 1.0);
}
