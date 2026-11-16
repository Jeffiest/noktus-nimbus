#version 450

// What the display gets: everything that's done to a finished picture for it goes here.

layout(set = 0, binding = 0) uniform sampler2D picture;

layout(push_constant) uniform Output {
    float step; // between one displayable level and the next, or 0 for an image that needs no dithering
    float solid; // above 0, paints the whole image, to tell a window that shows nothing from a picture that's black
    float encoding; // 0 sends the picture as it is, 1 is HDR10, 2 is scRGB
    float paper_white; // nits that the picture's 1 is shown at, in HDR
    float peak; // the most nits to send, in HDR, never under paper white
    float patch_count; // patches shown over the picture, in HDR
    vec2  patch_nits;
    vec4  patch_rects[2]; // in the output's pixels: left, top, right, bottom
    vec2  footprint; // the picture's texels an output pixel covers, each way
    float upscale_sharpen; // scaled up: how much is given back of what scaling softens, against the filtered read
} output_;

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;

// Interleaved gradient noise: even, and it doesn't move, since noise that crawls shows more than the banding it hides.
float Noise(vec2 pixel) {
    return fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
}

// Past white, light eases towards the peak. It leaves white at the slope it arrived with, so nothing up to white changes and nothing past it ends in a hard edge.
vec3 Shoulder(vec3 light) {
    const float headroom = max(output_.peak / output_.paper_white - 1.0, 1e-4);
    return mix(light, 1.0 + headroom * (1.0 - exp((1.0 - light) / headroom)), greaterThan(light, vec3(1.0)));
}

vec3 Rec709ToRec2020(vec3 color) {
    return mat3(0.627403896, 0.069097289, 0.016391439, 0.329283038, 0.919540395, 0.088013308, 0.043313066, 0.011362316, 0.895595253) * color;
}

// SMPTE ST 2084, from nits.
vec3 Pq(vec3 nits) {
    const float m1 = 2610.0 / 16384.0;
    const float m2 = 2523.0 / 32.0;
    const float c1 = 3424.0 / 4096.0;
    const float c2 = 2413.0 / 128.0;
    const float c3 = 2392.0 / 128.0;
    const vec3  power = pow(clamp(nits / 10000.0, 0.0, 1.0), vec3(m1));
    return pow((c1 + c2 * power) / (1.0 + c3 * power), vec3(m2));
}

vec3 Encode(vec3 nits) {
    return output_.encoding < 1.5 ? Pq(Rec709ToRec2020(nits)) : nits / 80.0; // scRGB's 1 is 80 nits
}

// Decoded with gamma 2.2, what an SDR display does with this picture, and not the piecewise sRGB curve, which would lift the darkest colours off black. Until the scene goes linear, this is
// also the only place it's linear.
vec3 Hdr(vec3 color) {
    vec3 nits = Shoulder(pow(max(color, vec3(0.0)), vec3(2.2))) * output_.paper_white;
    // A patch skips the shoulder and the peak, so that how bright the display can go is what's seen.
    for (int i = 0; i < int(output_.patch_count); i++) {
        const vec4 rect = output_.patch_rects[i];
        if (all(greaterThanEqual(gl_FragCoord.xy, rect.xy)) && all(lessThan(gl_FragCoord.xy, rect.zw))) {
            nits = vec3(output_.patch_nits[i]);
        }
    }
    return Encode(nits);
}

// The picture scaled up to the output (drawn smaller, for speed), by Catmull-Rom: sharper than filtering between two texels, as games scale a
// smaller picture up. Nine filtered reads stand in for its sixteen texels, the weights of each pair folded into where one read falls between them.
vec4 Upscaled() {
    const vec2 size = vec2(textureSize(picture, 0));
    const vec2 at = v_uv * size;
    const vec2 middle = floor(at - 0.5) + 0.5;
    const vec2 f = at - middle;
    const vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    const vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    const vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    const vec2 w3 = f * f * (-0.5 + 0.5 * f);
    const vec2 w12 = w1 + w2;
    const vec2 between = w2 / w12;
    const vec2 t0 = (middle - 1.0) / size;
    const vec2 t3 = (middle + 2.0) / size;
    const vec2 t12 = (middle + between) / size;
    vec4 color = texture(picture, vec2(t0.x, t0.y)) * w0.x * w0.y + texture(picture, vec2(t12.x, t0.y)) * w12.x * w0.y +
                 texture(picture, vec2(t3.x, t0.y)) * w3.x * w0.y + texture(picture, vec2(t0.x, t12.y)) * w0.x * w12.y +
                 texture(picture, vec2(t12.x, t12.y)) * w12.x * w12.y + texture(picture, vec2(t3.x, t12.y)) * w3.x * w12.y +
                 texture(picture, vec2(t0.x, t3.y)) * w0.x * w3.y + texture(picture, vec2(t12.x, t3.y)) * w12.x * w3.y +
                 texture(picture, vec2(t3.x, t3.y)) * w3.x * w3.y;
    color = max(color, vec4(0.0)); // its overshoot at a hard edge never below black
    // Sharpened as far as the picture was made smaller, away from what filtering between the four texels around gives, and held within those
    // four, so a hard edge doesn't ring and flat colour stays flat.
    if (output_.upscale_sharpen > 0.0) {
        const ivec2 corner = ivec2(floor(at - 0.5));
        const ivec2 most = ivec2(size) - 1;
        const vec4  a = texelFetch(picture, clamp(corner, ivec2(0), most), 0);
        const vec4  b = texelFetch(picture, clamp(corner + ivec2(1, 0), ivec2(0), most), 0);
        const vec4  c = texelFetch(picture, clamp(corner + ivec2(0, 1), ivec2(0), most), 0);
        const vec4  d = texelFetch(picture, clamp(corner + ivec2(1, 1), ivec2(0), most), 0);
        const vec4  low = min(min(a, b), min(c, d));
        const vec4  high = max(max(a, b), max(c, d));
        const vec4  filtered = texture(picture, v_uv);
        color = clamp(color + (color - filtered) * output_.upscale_sharpen * 2.0, low, high);
    }
    return color;
}

// The picture under this pixel. Drawn larger than the output (supersampled), it's averaged over the pixel's whole footprint, four filtered reads a
// quarter of the way in each way: exactly the four texels at twice the size, close to their area between. Drawn smaller, it's scaled up.
vec4 Picture() {
    if (max(output_.footprint.x, output_.footprint.y) < 1.0) {
        return Upscaled();
    }
    if (max(output_.footprint.x, output_.footprint.y) <= 1.0) {
        return texture(picture, v_uv);
    }
    const vec2 reach = output_.footprint * 0.25 / vec2(textureSize(picture, 0));
    return 0.25 * (texture(picture, v_uv + vec2(-reach.x, -reach.y)) + texture(picture, v_uv + vec2(reach.x, -reach.y)) +
                   texture(picture, v_uv + vec2(-reach.x, reach.y)) + texture(picture, v_uv + vec2(reach.x, reach.y)));
}

void main() {
    if (output_.solid > 0.0) {
        out_color = vec4(1.0, 0.0, 1.0, 1.0);
        return;
    }
    vec4 color = Picture();
    if (output_.encoding > 0.5) {
        color = vec4(Hdr(color.rgb), 1.0);
    }
    // Well under half a step either way, after encoding, since a step is an encoded one: a colour that reaches here exactly displayable can't round to another, so untouched art and true black stay as they are, and only what falls
    // between levels spreads across the two. A value within a sixth of a step of a level doesn't reach the next, so banding is softened, not removed. The rest of the half step is
    // room for a level's rounding in the scene's float, and for how a driver rounds to 8 bits, which the spec leaves it some choice in.
    color.rgb += (Noise(gl_FragCoord.xy) - 0.5) * 0.68 * output_.step;
    out_color = color;
}
