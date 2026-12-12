#version 450

// A fire's flame (Fire), drawn by the renderer itself (step 11, the owner's decision of 2026-11-18): a tongue of light rising from its foot, narrowing
// as it goes, its edge torn by rising, turning noise, white-yellow at its heart through orange to a dark red where it thins. Light, added to the linear
// scene: its heart past white, for bloom to spread; and, as the fire asks (Fire::glow), drawn again into bloom's first level, so it glows from its own
// shape. Generated from the fire's place, size and time, with nothing of the game's art. Hidden, a pixel at a
// time, where the scene stands nearer the eye than the flame's front: its half width in front of its foot, or one burning in a cup
// (Fire::cupped) less towards its foot, so the cup's near side hides what burns down inside it.

layout(push_constant) uniform Fire {
    vec4 unproject_w; // the scene projection's inverse, its last row: (ndc x, ndc y, depth, 1) to 1 / w
    vec4 place;       // its foot in the screen's 0 to 1, across and down; its half width there; its height there (up the screen)
    vec4 light;       // its light at its heart, in linear light; the eye distance (clip w) of its foot
    vec4 more;        // time in seconds; its own phase; how much of it the fog leaves, 0 to 1; its light's share here: 1 on the screen, its glow into bloom's
    vec4 shape;       // how calm it burns, 0 (a torch's, torn and swaying) to 1 (a candle's, a steady teardrop); its hue (Fire::hue), all 0 for fire's own
    vec4 body;        // how far it stands in front of its foot (half its width); how far its own cup doesn't hide it (Fire::seen_through); the share
                      // of the first at its foot (all of it from halfway up)
} fire_;

layout(set = 0, binding = 0) uniform sampler2D depth; // the scene's, read nearest

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;

// Without a sine, which loses its fine variation for large inputs in single precision (Dave Hoskins's hash).
float Hash(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

// Value noise, smoothly between the corners of a unit grid.
float Noise(vec2 p) {
    const vec2 cell = floor(p);
    const vec2 at = fract(p);
    const vec2 ease = at * at * (3.0 - 2.0 * at);
    const float a = Hash(cell);
    const float b = Hash(cell + vec2(1.0, 0.0));
    const float c = Hash(cell + vec2(0.0, 1.0));
    const float d = Hash(cell + vec2(1.0, 1.0));
    return mix(mix(a, b, ease.x), mix(c, d, ease.x), ease.y);
}

// Four octaves, 0 to 1.
float Turbulence(vec2 p) {
    return (0.5 * Noise(p) + 0.25 * Noise(p * 2.03) + 0.125 * Noise(p * 4.01) + 0.0625 * Noise(p * 8.1)) / 0.9375;
}

void main() {
    const vec2  uv = v_uv;
    const float across = (uv.x - fire_.place.x) / fire_.place.z; // -1 to 1 across its width
    const float up = (fire_.place.y - uv.y) / fire_.place.w;      // 0 at its foot, 1 at its tip
    if (abs(across) >= 1.0 || up <= -0.15 || up >= 1.0) {
        discard;
    }
    const float d = textureLod(depth, uv, 0.0).r;
    const float inverse_w = dot(fire_.unproject_w, vec4(uv * 2.0 - 1.0, d, 1.0));
    const float front = max(fire_.body.y, fire_.body.x * mix(fire_.body.z, 1.0, smoothstep(0.0, 0.5, up)));
    if (d > 0.0 && inverse_w > 1e-6 && 1.0 / inverse_w < fire_.light.w - front) {
        discard;
    }
    // Its noise's inputs kept small, where single precision keeps their detail: the pattern starts afresh every ten minutes, unseen in a flame.
    const float time = mod(fire_.more.x, 600.0);
    const float phase = fire_.more.y;
    const float rest = clamp(1.0 - up, 0.0, 1.0);
    const float calm = clamp(fire_.shape.x, 0.0, 1.0);
    // The air rises through it in strands, tearing its edge; it bends to and fro, its tip swaying most. A calm flame (a candle's) barely: its edge
    // whole, a slow lean and a flicker of its brightness.
    const float torn = mix(Turbulence(vec2(across * 5.0 + phase, up * 2.2 - time * 3.0)), 0.55 + 0.25 * (Noise(vec2(time * 4.0, phase)) - 0.5), calm);
    const float bend = (Turbulence(vec2(across * 1.1 + phase + 5.3, up * 1.9 - time * 3.1)) - 0.5) * 0.9 * up * (1.0 - 0.85 * calm);
    const float sway = (Noise(vec2(time * mix(0.9, 0.6, calm), phase)) - 0.5) * mix(0.4, 0.25, calm) * up * up + bend;
    // Widest a little above its foot, narrowing to its tip; its upper part breaking into tongues. A calm one a teardrop, whole to its point.
    const float profile = sqrt(clamp(up + 0.15, 0.0, 1.0)) * pow(rest, mix(0.85, 1.1, calm)) * 1.45;
    const float radius = 0.8 * profile * (0.6 + 0.7 * torn);
    const float body = 1.0 - smoothstep(radius * mix(0.25, 0.45, calm), max(radius, 1e-3), abs(across - sway));
    const float foot = smoothstep(-0.15, 0.06, up);
    const float tongues = mix(smoothstep(0.25, 0.65, torn + 0.75 * rest - 0.15), 1.0, calm);
    // A calm one hottest in its heart, low in it, white-yellow there as a candle's is.
    const float heat = clamp(body * foot * tongues * pow(rest, mix(1.1, 0.7, calm)) * (0.3 + 0.85 * torn) * (1.0 + 0.6 * calm), 0.0, 1.5);
    // Dark red where it thins, through a deep orange and yellow, to white only at its hottest.
    vec3 colour = mix(vec3(0.6, 0.07, 0.02), vec3(1.0, 0.26, 0.03), smoothstep(0.1, 0.4, heat));
    colour = mix(colour, vec3(1.0, 0.78, 0.3), smoothstep(0.55, 0.9, heat));
    colour = mix(colour, vec3(1.0, 0.95, 0.8), smoothstep(0.95, 1.25, heat));
    // A fire of another colour (a magic one, as the game's art for it is): that colour where it thins, paling towards white as it heats.
    const vec3 hue = fire_.shape.yzw;
    if (max(hue.r, max(hue.g, hue.b)) > 0.0) {
        colour = mix(hue * 0.45, hue, smoothstep(0.1, 0.5, heat));
        colour = mix(colour, mix(hue, vec3(1.0), 0.6), smoothstep(0.55, 0.9, heat));
        colour = mix(colour, vec3(1.0), smoothstep(0.95, 1.25, heat));
    }
    out_color = vec4(colour * heat * fire_.light.rgb * fire_.more.z * fire_.more.w, 1.0);
}
