#version 450

// TAA's resolve: the screen as drawn this frame, jittered, folded into the history carried along its motion. What it writes is the next frame's history,
// and what the sharpen reads. Everything but the history is read texel for texel.

layout(set = 0, binding = 0) uniform sampler2D current;  // the screen, jittered, filtered
layout(set = 0, binding = 1) uniform sampler2D history;  // the last resolve that counted, filtered
layout(set = 0, binding = 2) uniform sampler2D motion;   // where each pixel was, less where it is, in fractions of the picture
layout(set = 0, binding = 3) uniform sampler2D reactive; // how little the history counts
layout(set = 0, binding = 4) uniform sampler2D depth;    // reversed: nearer is more

layout(push_constant) uniform Resolve {
    float restart;   // 1: there's no history to follow, the current picture is all
    float use_depth; // 0: the GPU can't read depth, so each pixel takes its own motion
    vec2  jitter;    // where this frame drew what belongs at a pixel, from it, in fractions of the picture
} resolve_;

layout(location = 0) in vec2 v_uv;

layout(location = 0) out vec4 out_color;

// How much of the current picture is taken at rest, and moving fast. Less is smoother and steadier; more follows change sooner and blurs less in motion.
const float kAtRest = 0.1;
const float kMoving = 0.2;
const float kFastPixels = 16.0;
// How far past the neighbourhood's spread the history may stand, in standard deviations: wider at rest, where jittered edges need the room, and tighter
// moving, against ghosts.
const float kSpreadAtRest = 1.25;
const float kSpreadMoving = 0.75;
// How narrow the rebuilding of this frame's pixel is: more is sharper, less is steadier. Unreal's TAA takes 2.29, close to Blackman-Harris.
const float kRebuildNarrow = 2.29;

vec3 ToYCoCg(vec3 c) {
    return vec3(0.25 * c.r + 0.5 * c.g + 0.25 * c.b, 0.5 * c.r - 0.5 * c.b, -0.25 * c.r + 0.5 * c.g - 0.25 * c.b);
}

vec3 FromYCoCg(vec3 c) {
    return vec3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}

// Catmull-Rom from five bilinear taps (the four corners' weights are small enough to leave out), which keeps the history from softening frame by frame
// as plain filtering would.
vec3 CatmullRom(sampler2D history, vec2 uv) {
    const vec2 size = vec2(textureSize(history, 0));
    const vec2 position = uv * size;
    const vec2 centre = floor(position - 0.5) + 0.5;
    const vec2 f = position - centre;
    const vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    const vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    const vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    const vec2 w3 = f * f * (-0.5 + 0.5 * f);
    const vec2 w12 = w1 + w2;
    const vec2 at0 = (centre - 1.0) / size;
    const vec2 at3 = (centre + 2.0) / size;
    const vec2 at12 = (centre + w2 / w12) / size;
    const float a = w12.x * w0.y;
    const float b = w0.x * w12.y;
    const float c = w12.x * w12.y;
    const float d = w3.x * w12.y;
    const float e = w12.x * w3.y;
    const vec3  sum = texture(history, vec2(at12.x, at0.y)).rgb * a + texture(history, vec2(at0.x, at12.y)).rgb * b + texture(history, at12).rgb * c +
                     texture(history, vec2(at3.x, at12.y)).rgb * d + texture(history, vec2(at12.x, at3.y)).rgb * e;
    return max(sum / (a + b + c + d + e), vec3(0.0));
}

// Moves the history toward the neighbourhood's middle until it's inside the box, which keeps its hue where clamping each channel wouldn't.
vec3 ClipToBox(vec3 colour, vec3 low, vec3 high) {
    const vec3 middle = 0.5 * (high + low);
    const vec3 half_size = max(0.5 * (high - low), vec3(1e-5));
    const vec3 offset = colour - middle;
    const vec3 reach = abs(offset / half_size);
    const float most = max(reach.x, max(reach.y, reach.z));
    return most > 1.0 ? middle + offset / most : colour;
}

void main() {
    const ivec2 size = textureSize(current, 0);
    const ivec2 here = ivec2(gl_FragCoord.xy);
    const vec4  drawn = texelFetch(current, here, 0);

    // This frame at the pixel's middle, rebuilt from the 3x3's samples, each drawn its jitter away from its own middle, weighted by how near the place
    // it shows is to this one (a Gaussian close to Blackman-Harris, as Unreal's TAA takes). Taken as drawn, the pixel would carry the jitter, and fine
    // detail (Toan's eyes) would shake from frame to frame.
    const vec2 jitter_pixels = resolve_.jitter * vec2(size);
    vec3       rebuilt = vec3(0.0);
    float      rebuilt_weight = 0.0;
    vec3  sum = vec3(0.0);
    vec3  squares = vec3(0.0);
    vec3  low = vec3(1e9);
    vec3  high = vec3(-1e9);
    // Ties keep the pixel's own motion.
    float nearest = resolve_.use_depth > 0.0 ? texelFetch(depth, here, 0).r : 0.0;
    ivec2 nearest_at = here;
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            const ivec2 at = clamp(here + ivec2(x, y), ivec2(0), size - 1);
            const vec3  drawn_there = texelFetch(current, at, 0).rgb;
            const vec2  apart = vec2(x, y) - jitter_pixels;
            // 2D fixed on the screen isn't rebuilt from, so none of it spreads into what's around it.
            const float weight = texelFetch(reactive, at, 0).r >= 1.0 ? 0.0 : exp(-kRebuildNarrow * dot(apart, apart));
            rebuilt += drawn_there * weight;
            rebuilt_weight += weight;
            const vec3  colour = ToYCoCg(drawn_there);
            sum += colour;
            squares += colour * colour;
            low = min(low, colour);
            high = max(high, colour);
            if (resolve_.use_depth > 0.0) {
                const float d = texelFetch(depth, at, 0).r;
                if (d > nearest) {
                    nearest = d;
                    nearest_at = at;
                }
            }
        }
    }

    const float react = texelFetch(reactive, here, 0).r;
    // 2D fixed on the screen, unjittered, is shown exactly as drawn (reactive 1 is its alone).
    if (react >= 1.0) {
        out_color = drawn;
        return;
    }
    const vec3 steady = rebuilt_weight > 0.0 ? rebuilt / rebuilt_weight : drawn.rgb;
    const vec2 moved = texelFetch(motion, nearest_at, 0).xy;
    const vec2 was = v_uv + moved;
    if (resolve_.restart > 0.0 || any(lessThan(was, vec2(0.0))) || any(greaterThan(was, vec2(1.0)))) {
        out_color = vec4(steady, drawn.a);
        return;
    }

    const float speed = clamp(length(moved * vec2(size)) / kFastPixels, 0.0, 1.0);
    const vec3  mean = sum / 9.0;
    const vec3  spread = sqrt(max(squares / 9.0 - mean * mean, vec3(0.0))) * mix(kSpreadAtRest, kSpreadMoving, speed);
    const vec3  box_low = max(mean - spread, low);
    const vec3  box_high = min(mean + spread, high);
    const vec3  kept = ClipToBox(ToYCoCg(CatmullRom(history, was)), box_low, box_high);
    const float take = max(mix(kAtRest, kMoving, speed), react);
    const vec3  now = ToYCoCg(steady);

    // Each side weighted against its brightness, so a lone bright pixel can't flicker the average.
    const float now_weight = take / (1.0 + now.x);
    const float kept_weight = (1.0 - take) / (1.0 + max(kept.x, 0.0));
    const vec3  blended = (now * now_weight + kept * kept_weight) / (now_weight + kept_weight);
    out_color = vec4(max(FromYCoCg(blended), vec3(0.0)), drawn.a);
}
