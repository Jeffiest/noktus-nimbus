#version 450

// A fire's heat: what's seen through the air rising over it bent, wavering, strongest just over the flame and easing out as it rises and towards its
// sides. Only what's behind the heat is bent, and never from something in front of it, so nothing nearer the eye smears.

layout(push_constant) uniform Heat {
    vec4 unproject_w; // the scene projection's inverse, its last row: (ndc x, ndc y, depth, 1) to 1 / w
    vec4 column;      // the rising air in the screen's 0 to 1: its foot's middle across and down, its half width, its height (signed: up the screen is less)
    vec4 more;        // nearer than this eye distance nothing is bent; the most bend, a share of the half width; time in seconds; the source's own phase
} heat_;

layout(set = 0, binding = 0) uniform sampler2D scene; // a copy of the screen as drawn so far
layout(set = 0, binding = 1) uniform sampler2D depth; // the scene's

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;

float EyeDistance(vec2 uv) {
    const float inverse_w = dot(heat_.unproject_w, vec4(uv * 2.0 - 1.0, texture(depth, uv).r, 1.0));
    return inverse_w > 1e-6 ? 1.0 / inverse_w : 1e30;
}

void main() {
    const vec2  size = vec2(textureSize(depth, 0));
    const vec2  uv = gl_FragCoord.xy / size;
    const float across = (uv.x - heat_.column.x) / heat_.column.z;
    const float up = (heat_.column.y - uv.y) / heat_.column.w;
    // The foot reaches a little below where the heat rises from, so the flame's own tip wavers with the air over it.
    if (abs(across) >= 1.0 || up <= -0.15 || up >= 1.0 || EyeDistance(uv) < heat_.more.x) {
        discard;
    }
    const float weight = (1.0 - across * across) * smoothstep(-0.15, 0.1, up) * (1.0 - up) * (1.0 - up);
    const float time = heat_.more.z;
    const float phase = heat_.more.w;
    // Ripples rising through the column at its own scale, so a far fire's air wavers as a near one's does, only smaller; two of them, each wandering with
    // the other, so they never settle into stripes.
    const float rise = sin(up * 14.0 - time * 7.0 + phase + 1.6 * sin(across * 2.7 + time * 1.9 + phase));
    const float sway = sin(up * 9.0 - time * 4.3 + 1.7 * phase + across * 3.1);
    const vec2  bend = weight * heat_.more.y * heat_.column.z * vec2(rise, 0.5 * sway * size.x / size.y);
    vec2        bent = clamp(uv + bend, vec2(0.5) / size, vec2(1.0) - vec2(0.5) / size);
    if (EyeDistance(bent) < heat_.more.x) {
        bent = uv;
    }
    out_color = vec4(texture(scene, bent).rgb, 1.0);
}
