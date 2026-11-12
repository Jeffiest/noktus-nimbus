// Shared by the focus passes (depth of field and heat haze): what they're pushed, and how far away and how blurred a pixel is.

layout(push_constant) uniform Focus {
    vec4 unproject_w; // the scene projection's inverse, its last row: (ndc x, ndc y, depth, 1) to 1 / w
    vec4 bands;       // depth of field: near, near band, far, far band; haze: start, end, most bend (share of the height), time in seconds
    vec4 extra;       // depth of field: near blur, far blur, and for the blur pass its deviation across and down, in texels, in z and w; haze: the frame's texels' centres, left, top, right, bottom
} focus_;

// How far from the eye what's drawn at uv is, as fog counts it. Nothing drawn (depth's clear, reversed) is endlessly far.
float EyeDistance(vec2 uv, float depth) {
    const float inverse_w = dot(focus_.unproject_w, vec4(uv * 2.0 - 1.0, depth, 1.0));
    return inverse_w > 1e-6 ? 1.0 / inverse_w : 1e30;
}

// How blurred what's at that distance is, 0 to 1.
float Blur(float w) {
    const float near = focus_.extra.x * smoothstep(focus_.bands.x, focus_.bands.x + max(focus_.bands.y, 1e-3), w);
    const float far = focus_.extra.y * smoothstep(focus_.bands.z, focus_.bands.z + max(focus_.bands.w, 1e-3), w);
    return clamp(max(near, far), 0.0, 1.0);
}
