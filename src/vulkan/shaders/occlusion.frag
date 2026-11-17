#version 450

// Ambient occlusion (step 9), as GTAO works it out (Jimenez et al., "Practical Real-Time Strategies for Accurate Indirect Occlusion", 2016; the owner's
// choice of 2026-11-15): how much of the ambient reaches each pixel of the scene, from the depth of its solid world, drawn first at half the screen's
// size. The hemisphere over a pixel is cut into slices through the eye; in each, the horizon on either side is the highest that what's around rises
// within a radius in the world's units, and the share of light that comes in between the two horizons, weighed by the cosine on the surface, is worked
// out exactly. What lies near the radius's edge counts less, to nothing at it. The slices and steps are turned by a 4 by 4 pattern, which the blur
// after (occlusion_blur.frag) evens out.

layout(push_constant) uniform Occlusion {
    mat4  unproject;       // the scene's projection's inverse: (ndc x, ndc y, depth, 1) to the eye's space, over w
    vec2  pixel;           // one texel of the depth, in 0 to 1
    float radius;          // how far around a pixel what stands there counts, in the eye's units
    float strength;        // the share reaching raised to this: 1 is as GTAO works it out, more darkens it further
    float pixels_per_unit; // how many texels a unit across covers, at an eye distance of 1
    float most_pixels;     // the furthest out a sample goes, in texels
} occlusion_;

layout(set = 0, binding = 0) uniform sampler2D depth; // reversed (nearer is more, 0 nothing drawn), read nearest
layout(set = 0, binding = 1) uniform sampler2D mask;  // 1 where a character was drawn: a character is darkened by the world alone, never by
                                                      // itself (its hat's brim and hair over its face) or another

layout(location = 0) out vec4 out_color; // r: the share of the ambient that reaches, g: the eye distance (clip w), b: a character, for the blur and
                                         // the meshes

const int   kSlices = 4;
const int   kSteps = 4;         // each side of a slice
const float kFalloff = 0.6;     // the outer share of the radius over which what's there fades to counting for nothing
const float kAbove = 0.05;      // how far above the pixel's surface (the sine of 3 degrees) something must rise to count
const float kPi = 3.14159265;
const float kHalfPi = 1.57079633;
const float kNothing = 65504.0; // the eye distance written where nothing was drawn: as far as half floats go

// 4 by 4 ordered dither, a sixteenth apart.
const float kPattern[16] = float[16](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);

vec3 EyeAt(vec2 uv, float d) {
    const vec4 eye = occlusion_.unproject * vec4(uv * 2.0 - 1.0, d, 1.0);
    return eye.xyz / eye.w;
}

// From a pixel to its neighbour on one side, or from the other side's to it: whichever lies nearer, so an edge doesn't bend the normal.
vec3 Across(vec2 uv, vec3 here, vec2 step_) {
    const float after = textureLod(depth, uv + step_, 0.0).r;
    const float before = textureLod(depth, uv - step_, 0.0).r;
    const vec3  forward = after > 0.0 ? EyeAt(uv + step_, after) - here : vec3(1e30);
    const vec3  backward = before > 0.0 ? here - EyeAt(uv - step_, before) : vec3(1e30);
    return dot(forward, forward) < dot(backward, backward) ? forward : backward;
}

void main() {
    const vec2  uv = gl_FragCoord.xy * occlusion_.pixel;
    const float d = textureLod(depth, uv, 0.0).r;
    const vec4  eye = occlusion_.unproject * vec4(uv * 2.0 - 1.0, d, 1.0);
    if (!(d > 0.0) || !(eye.w > 0.0)) {
        out_color = vec4(1.0, kNothing, 0.0, 1.0);
        return;
    }
    const float character = textureLod(mask, uv, 0.0).r;
    const vec3  here = eye.xyz / eye.w;
    const float distance_ = min(1.0 / eye.w, kNothing);
    const float reach = occlusion_.radius * occlusion_.pixels_per_unit / distance_;
    vec3        normal = cross(Across(uv, here, vec2(occlusion_.pixel.x, 0.0)), Across(uv, here, vec2(0.0, occlusion_.pixel.y)));
    if (reach < 1.0 || !(dot(normal, normal) > 0.0) || any(isinf(normal)) || any(isnan(normal))) {
        out_color = vec4(1.0, distance_, character, 1.0); // too far for its radius to cover a texel, or no surface to speak of
        return;
    }
    normal = normalize(normal);
    if (dot(normal, here) > 0.0) {
        normal = -normal; // towards the eye, at the origin
    }
    const vec3  view = normalize(-here); // towards the eye
    const ivec2 cell = ivec2(gl_FragCoord.xy) & 3;
    const float turn = kPattern[cell.y * 4 + cell.x] / 16.0;
    const float start = kPattern[((cell.y + 2) & 3) * 4 + ((cell.x + 1) & 3)] / 16.0;
    const float out_to = min(reach, occlusion_.most_pixels);
    // The slices turn evenly round the view, as GTAO's sum over them takes them: built round it in the eye's space, not from directions on the screen,
    // which perspective spreads unevenly away from the picture's middle. Each is sampled along the line on the screen that it lies over: the step
    // across the screen whose point (at the pixel's depth) stays in the slice, from how a texel's step each way moves in the eye's space.
    const vec3  step_x = EyeAt(uv + vec2(occlusion_.pixel.x, 0.0), d) - here;
    const vec3  step_y = EyeAt(uv + vec2(0.0, occlusion_.pixel.y), d) - here;
    const vec3  up = abs(view.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    const vec3  first = normalize(cross(view, up));
    const vec3  second = cross(view, first);
    float       visible = 0.0;
    for (int i = 0; i < kSlices; i++) {
        const float angle = (float(i) + turn) * (kPi / float(kSlices));
        const vec3  across = cos(angle) * first + sin(angle) * second; // the slice's positive side, square to the view
        const vec3  axis = cross(across, view);
        vec2        line = vec2(-dot(step_y, axis), dot(step_x, axis));
        // With no line on the screen to sample along (never, short of a degenerate projection), the slice counts as open.
        const bool  sampled = dot(line, line) > 0.0;
        if (dot(step_x * line.x + step_y * line.y, across) < 0.0) {
            line = -line;
        }
        const vec2 direction = sampled ? normalize(line) * occlusion_.pixel : vec2(0.0);
        const vec3  projected = normal - axis * dot(normal, axis); // the normal in the slice
        const float projected_length = length(projected);
        if (!(projected_length > 1e-6)) {
            continue;
        }
        const float cos_normal = clamp(dot(projected, view) / projected_length, -1.0, 1.0);
        const float n = atan(dot(projected, across), dot(projected, view)); // the normal's angle from the view, towards the slice's positive side
        // Each side's horizon as its cosine from the view: none higher than the surface's own plane to start with.
        const float lowest[2] = float[2](cos(n + kHalfPi), cos(n - kHalfPi));
        float       highest[2] = lowest;
        for (int side = 0; side < 2; side++) {
            const float sign_ = side == 0 ? 1.0 : -1.0;
            for (int s = 0; s < kSteps && sampled; s++) {
                // Bunched towards the pixel, where what meets it stands: a wall seen at a slant is foreshortened onto the screen.
                const float along = (float(s) + start) / float(kSteps);
                // At a texel's middle, where the depth read there was drawn: anywhere else, a flat surface would seem to rise and fall.
                const vec2  at = (floor((uv + sign_ * direction * (1.0 + along * along * out_to)) / occlusion_.pixel) + 0.5) * occlusion_.pixel;
                if (any(lessThan(at, vec2(0.0))) || any(greaterThan(at, vec2(1.0)))) {
                    break;
                }
                const float there = textureLod(depth, at, 0.0).r;
                if (!(there > 0.0) || (character > 0.5 && textureLod(mask, at, 0.0).r > 0.5)) {
                    continue;
                }
                const vec3  towards = EyeAt(at, there) - here;
                const float apart = length(towards);
                if (!(apart > 1e-4)) {
                    continue;
                }
                // Only what rises above the pixel's own surface: a sample a texel's middle away lies a little off the slice, and on a flat surface
                // would seem to.
                const vec3 way = towards / apart;
                if (dot(way, normal) < kAbove) {
                    continue;
                }
                const float weight = clamp((occlusion_.radius - apart) / (occlusion_.radius * kFalloff), 0.0, 1.0);
                highest[side] = max(highest[side], mix(lowest[side], dot(way, view), weight));
            }
        }
        // The horizons as angles from the view, held within a quarter turn of the normal, and the cosine-weighted light between them.
        const float h1 = n + min(acos(clamp(highest[0], -1.0, 1.0)) - n, kHalfPi);
        const float h0 = n + max(-acos(clamp(highest[1], -1.0, 1.0)) - n, -kHalfPi);
        const float arc0 = (cos_normal + 2.0 * h0 * sin(n) - cos(2.0 * h0 - n)) / 4.0;
        const float arc1 = (cos_normal + 2.0 * h1 * sin(n) - cos(2.0 * h1 - n)) / 4.0;
        visible += projected_length * (arc0 + arc1);
    }
    // Strength 0 darkens nothing; pow(0, 0) isn't defined.
    const float reaching = occlusion_.strength > 0.0 ? pow(clamp(visible / float(kSlices), 0.0, 1.0), occlusion_.strength) : 1.0;
    out_color = vec4(reaching, distance_, character, 1.0);
}
