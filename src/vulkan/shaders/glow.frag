#version 450

// A glow's bright heart (Glow): light past white at its middle, falling away as glare does to nothing at its edge, into the frame's glows, which Bloom adds to its
// first level so the pyramid spreads them round about. Hidden, a pixel at a time, where the scene stands nearer the eye than the glow's front, as the
// game's halo was by its depth test.

layout(push_constant) uniform Glow {
    vec4 unproject_w; // the scene projection's inverse, its last row: (ndc x, ndc y, depth, 1) to 1 / w
    vec4 place;       // its middle in the screen's 0 to 1, across and down; its radius there, across and down
    vec4 color;       // its light at its middle, in linear light; the eye distance (clip w) of its front, nearer than which the scene hides it
} glow_;

layout(set = 0, binding = 0) uniform sampler2D depth; // the scene's, read nearest

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;

// The glare's spread over the glow's disc, its weight's sum: (ln(1 + k) / k - edge) / (1 - edge), the heart k being one over its radius squared.
float Spread(float k, float edge) {
    return (log(1.0 + k) / k - edge) / (1.0 - edge);
}

void main() {
    const vec2  uv = v_uv;
    const vec2  from = (uv - glow_.place.xy) / glow_.place.zw;
    // A pixel, in the glow's radius: taken before anything's thrown away, while the quad's pixels all run.
    const vec2  pixel = abs(dFdx(from)) + abs(dFdy(from));
    const float out_ = dot(from, from);
    if (out_ >= 1.0) {
        discard;
    }
    const float d = textureLod(depth, uv, 0.0).r;
    const float inverse_w = dot(glow_.unproject_w, vec4(uv * 2.0 - 1.0, d, 1.0));
    if (d > 0.0 && inverse_w > 1e-6 && 1.0 / inverse_w < glow_.color.w) {
        discard;
    }
    // Falling away as glare round a bright light does, about as the square of the distance from a small heart (a sixth of its radius): bright at
    // the light, a long faint fall, and no edge to be seen, eased to nothing at its radius. The first shape, (1 - r²)³, held its light over most of
    // its width and read as a pale ball round the lamp (the owner's look, 2026-11-18).
    // The heart is never narrower than a pixel: a far glow, a pixel and a half across at the least (kGlowLeastPixels), would otherwise brighten and
    // dim three times over as it moved across the pixels, its heart falling between them (under a tenth, at a pixel). Widened, it's dimmed by as
    // much as it spreads, so a glow gives the same light at any size.
    const float kHeart = 1.0 / 6.0;
    const float heart = clamp(max(pixel.x, pixel.y), kHeart, 1.0);
    const float k = 1.0 / (heart * heart);
    const float k_own = 1.0 / (kHeart * kHeart);
    const float edge = 1.0 / (1.0 + k);
    const float edge_own = 1.0 / (1.0 + k_own);
    const float weight = (1.0 / (1.0 + k * out_) - edge) / (1.0 - edge) * Spread(k_own, edge_own) / Spread(k, edge);
    out_color = vec4(glow_.color.rgb * weight, 1.0);
}
