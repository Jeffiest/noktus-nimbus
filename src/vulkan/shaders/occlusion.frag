#version 450

// Ambient occlusion (step 9): how much of the ambient reaches each pixel of the scene, worked out from the depth of its solid world, drawn first at half
// the screen's size. Around each pixel, samples along a few directions, out to a radius in the world's units: whatever stands above the pixel's surface
// within it blocks some of the sky's and the room's light, the more the more squarely it stands over the surface and the nearer it is (the falloff of
// HBAO+ and Alchemy AO). The directions and steps are turned by a 4 by 4 pattern, which the blur after (occlusion_blur.frag) evens out.

layout(push_constant) uniform Occlusion {
    mat4  unproject;       // the scene's projection's inverse: (ndc x, ndc y, depth, 1) to the eye's space, over w
    vec2  pixel;           // one texel of the depth, in 0 to 1
    float radius;          // how far around a pixel what stands there counts, in the eye's units
    float strength;        // how much a pixel fully closed in loses
    float pixels_per_unit; // how many texels a unit across covers, at an eye distance of 1
    float most_pixels;     // the furthest out a sample goes, in texels
} occlusion_;

layout(set = 0, binding = 0) uniform sampler2D depth; // reversed (nearer is more, 0 nothing drawn), read nearest
layout(set = 0, binding = 1) uniform sampler2D mask;  // 1 where a character was drawn: a character is darkened by the world alone, never by
                                                      // itself (its hat's brim and hair over its face) or another

layout(location = 0) out vec4 out_color; // r: the share of the ambient that reaches, g: the eye distance (clip w), b: a character, for the blur and
                                         // the meshes

const int   kDirections = 4;
const int   kSteps = 4;
const float kBias = 0.1;        // a surface's own slight bends don't darken it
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
    const ivec2 cell = ivec2(gl_FragCoord.xy) & 3;
    const float turn = kPattern[cell.y * 4 + cell.x] / 16.0;
    const float start = kPattern[((cell.y + 2) & 3) * 4 + ((cell.x + 1) & 3)] / 16.0;
    const float radius2 = occlusion_.radius * occlusion_.radius;
    const float out_to = min(reach, occlusion_.most_pixels);
    float       occluded = 0.0;
    for (int i = 0; i < kDirections; i++) {
        const float angle = (float(i) + turn) * (6.2831853 / float(kDirections));
        const vec2  direction = vec2(cos(angle), sin(angle)) * occlusion_.pixel;
        for (int s = 0; s < kSteps; s++) {
            // Bunched towards the pixel, where what meets it stands (GTAO's spread): a wall seen at a slant is foreshortened onto the screen.
            const float along = (float(s) + start) / float(kSteps);
            const vec2  at = uv + direction * (1.0 + along * along * out_to);
            if (any(lessThan(at, vec2(0.0))) || any(greaterThan(at, vec2(1.0)))) {
                break;
            }
            const float there = textureLod(depth, at, 0.0).r;
            if (!(there > 0.0) || (character > 0.5 && textureLod(mask, at, 0.0).r > 0.5)) {
                continue;
            }
            const vec3  towards = EyeAt(at, there) - here;
            const float apart2 = dot(towards, towards);
            if (!(apart2 > 1e-8)) {
                continue;
            }
            const float facing = dot(normal, towards) * inversesqrt(apart2);
            occluded += max(facing - kBias, 0.0) * max(1.0 - apart2 / radius2, 0.0);
        }
    }
    const float reaching = clamp(1.0 - occlusion_.strength * occluded / float(kDirections * kSteps), 0.0, 1.0);
    out_color = vec4(reaching, distance_, character, 1.0);
}
