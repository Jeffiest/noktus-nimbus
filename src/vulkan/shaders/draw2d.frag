#version 450
#extension GL_GOOGLE_include_directive : require
#ifdef EARLY
// Foliage's colour after its depth pre-pass: tested against the depth it laid down before any of it is lit, so each pixel is lit once.
layout(early_fragment_tests) in;
#endif

#include "colour.glsl"
#ifdef MESH
#include "object.glsl"
#define POINT_LIGHTS_READ
#include "lights.glsl"
layout(set = 0, binding = 3) uniform sampler2DArrayShadow shadow_map; // the sun's cascades
layout(set = 0, binding = 7) uniform sampler2D occlusion; // with kOccluded: ambient occlusion at half the screen's size, r reaching, g eye distance
layout(set = 0, binding = 9) uniform sampler2D detail_normal; // with kObjectDetail: a normal map tilting the normal at each pixel
layout(set = 0, binding = 10) uniform sampler2D detail_occlusion; // with kObjectDetailOcclusion: how much of the ambient reaches each texel
layout(set = 0, binding = 12) uniform sampler2D path_map;         // with kObjectPath: a path's ground, its height and its edge (path.glsl)
#include "path.glsl"
#endif
#ifdef PROJECT
layout(set = 0, binding = 4) uniform sampler2D scene_depth; // a path's ground laid onto the ground under it: the scene's, attached read-only meanwhile
#endif
#ifdef REFRACT
layout(set = 0, binding = 4) uniform sampler2D scene_depth; // the scene's, attached read-only meanwhile
layout(set = 0, binding = 5) uniform sampler2D reflection;  // with kWaterPlanar: the scene drawn again, mirrored in the water's plane
layout(set = 0, binding = 6) uniform samplerCube environment; // with kWaterEnvironment: the generic environment, in the world's directions, linear
layout(set = 0, binding = 8) uniform sampler2D water_pattern;  // with kObjectWaterPattern: the water's own pattern (a river's scrolling texture), at v_uv
#endif

layout(set = 0, binding = 0) uniform sampler2D albedo;

layout(push_constant) uniform Surface {
    vec4 fog_color;
    float missing_alpha;
    float alpha_reference;
    uint flags;
    uint alpha_test;
    vec4 class_color; // its class's colour, alpha 1, when showing classes
    float reactive;    // with motion: how little its history counts, 0 to 1
    uint motion_flags;
    float emissive_r; // light of its own, as a share of the surface as drawn, onto the linear scene's screen, linear or encoded
    float emissive_g;
    float emissive_b;
    float water_clarity; // water drawn from what's behind it: through this much of it, what's behind is tinted by the water once more; 0 for none
    uint water_flags;    // kWaterPlanar, kWaterReflectionLinear
} surface;

const uint kWaterPlanar = 1u;           // the water's reflection is the planar one (binding 5)
const uint kWaterReflectionLinear = 2u; // which holds linear light
const uint kWaterEnvironment = 4u;      // the generic environment (binding 6) is made this frame

const uint kTextured = 1u;
const uint kNoTextureAlpha = 2u; // the texture's alpha doesn't count: missing_alpha stands in
const uint kBlackIsClear = 4u;
const uint kFog = 8u;
const uint kSolidAlpha = 16u; // drawn into the interface's target, where an opaque draw covers what's under it whole
const uint kTexelLinear = 32u; // its texture holds linear light (a surface drawn while the scene was linear): encoded to shade, as the art is
const uint kFogFadesAlpha = 128u; // a darkening (Darken, Subtractive): fog fades how much it darkens, rather than mixing a colour Darken never uses
                                  // and Subtractive would take away more of deep in a light fog
const uint kLinearOut = 64u;   // drawn onto linear light: shaded as the art is, in the display's encoding, then decoded, so that it blends in linear
const uint kLinearLight = 256u; // a lit mesh on the linear scene's screen: lit in linear light (LinearLight)
const uint kUnclipped = 512u;   // and solid: its light kept past white, for the tone map; what blends keeps the game's clamp
const uint kOccluded = 1024u;   // and the frame's ambient occlusion (binding 7) is made for where it's drawn
const uint kKeepCoverage = 4096u; // a cutout mesh: its alpha raised by the mip level read, so it keeps its coverage at a distance
const uint kFogInLight = 2048u; // what covers, with linear light and fog in light asked for: its fog mixed in light (FogInLight), not in the display's encoding

// Fog mixed in light (step 11; off by default since the owner's look at Matataki, 2026-11-18): what covers goes towards the fog's colour as light does, so far darks lift more
// and far highlights less than when mixed in the display's encoding. Each channel's share is set so a surface of this brightness (the game's
// middling surfaces, in the display's encoding) fogs exactly as the game's did at any distance, keeping a town's distance looking as it was.
const float kFogMatched = 0.35;

vec3 FogInLight(vec3 encoded, vec3 fog, float clear) {
    const vec3 fog_light = Decode(fog);
    const vec3 matched = Decode(vec3(kFogMatched));
    const vec3 apart = matched - fog_light;
    const vec3 wanted = Decode(mix(fog, vec3(kFogMatched), clear)) - fog_light;
    const vec3 share = clamp(mix(vec3(clear), wanted / apart, greaterThan(abs(apart), vec3(1e-4))), 0.0, 1.0);
    return Encode(mix(fog_light, Decode(encoded), share));
}

const uint kStill = 1u;              // motion: drawn where it was, whatever its vertices say: 2D fixed on the screen, unjittered
const uint kCoverAlpha = 2u;         // reactive: its alpha, times reactive
const uint kCoverColour = 4u;        // reactive: its brightest channel, times reactive
const uint kCoverColourByAlpha = 8u; // reactive: its brightest channel times its alpha, times reactive
const uint kCoverScreen = 16u;       // reactive: its brightest channel or how much it darkens, whichever's more, times reactive

layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_color;
layout(location = 2) noperspective in float v_fog;
#ifdef MESH
layout(location = 5) in vec3 v_normal;
layout(location = 6) in vec3 v_eye;
layout(location = 7) in vec3 v_cluster;
layout(location = 8) in float v_clip;
layout(location = 9) in vec2 v_ripple;
layout(location = 10) in vec3 v_place;
layout(location = 11) in float v_occlusion;
#endif

layout(location = 0) out vec4 out_color;
#ifdef MOTION
layout(location = 3) in vec4 v_current;
layout(location = 4) in vec4 v_previous;
// Where it was in the frame shown before, less where it is, in fractions of the image (FSR's and DLSS's direction), and how little its history counts. A
// pipeline writes neither, motion and reactive, or reactive alone, by the draw's class; one raising reactive also writes motion where its alpha says
// (see below).
layout(location = 1) out vec4 out_motion;
layout(location = 2) out float out_reactive;

// Alpha this close to 1 is solid.
const float kSolid = 0.99;
// The most reactive what's in the world says: reactive 1 is kept for 2D fixed on the screen, which anti-aliasing shows exactly as drawn. The world's,
// jittered, is shown with its jitter taken out.
const float kWorldMostReactive = 254.0 / 255.0;

void WriteMotion(vec4 color) {
    vec2 now = v_current.xy / v_current.w;
    vec2 before = v_previous.w > 0.0 ? v_previous.xy / v_previous.w : now; // what was behind the camera has no place to have been
    const bool fixed_2d = (surface.motion_flags & kStill) != 0u;
    out_motion = vec4(fixed_2d ? vec2(0.0) : (before - now) * 0.5, 0.0, 1.0);
    // How much of what's under it a blended draw changes: an alpha blend by its alpha, what adds by its colour.
    float brightest = max(color.r, max(color.g, color.b));
    float cover = (surface.motion_flags & kCoverAlpha) != 0u          ? color.a
                : (surface.motion_flags & kCoverColour) != 0u         ? brightest
                : (surface.motion_flags & kCoverColourByAlpha) != 0u  ? brightest * color.a
                : (surface.motion_flags & kCoverScreen) != 0u         ? max(brightest, 1.0 - color.a)
                                                                       : 1.0;
    // A see-through surface in the world that's solid here is a surface like any other: it says where it was, and its history counts. Reactive is raised
    // by maximum, so what something drawn before raised here stays (a glow behind a face's solid part).
    if (!fixed_2d && (surface.motion_flags & kCoverAlpha) != 0u && color.a >= kSolid) {
        out_reactive = 0.0;
        return;
    }
    out_motion.a = 0.0; // where it isn't, what's under it says where it was
    out_reactive = clamp(cover, 0.0, 1.0) * surface.reactive;
    out_reactive = fixed_2d ? out_reactive : min(out_reactive, kWorldMostReactive);
}
#else
void WriteMotion(vec4 color) {}
#endif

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

#ifdef MESH
// The pixel's normal. Where a triangle's corners face opposite ways it passes through nothing: there, none, so the ambient alone, never NaN.
// With a normal map, tilted as the map says, in the tangent frame the triangle's place and uvs give across the screen (no tangents stored).
vec3 Normal() {
    // The derivatives first, while every pixel of the quad runs this: past a branch that differs between them they'd be undefined.
    const vec2  uv = v_uv * object.detail.y;
    const vec3  across = dFdx(v_place);
    const vec3  down = dFdy(v_place);
    const vec2  uv_across = dFdx(uv);
    const vec2  uv_down = dFdy(uv);
    const float length_ = length(v_normal);
    if (length_ <= 1e-6) {
        return vec3(0.0);
    }
    const vec3 normal = v_normal / length_;
    if ((object.flags & kObjectDetail) == 0u) {
        return normal;
    }
    const vec3  down_side = cross(down, normal);
    const vec3  across_side = cross(normal, across);
    // The frame comes out as the screen's axes turn round the surface: on a surface facing the eye, with the screen's rows running down, it points
    // against u and v, which drew every map's bumps as dents (the owner, 2026-12-08: "the normals are being rendered inverted"). Turned to point
    // along them, whichever way the surface faces.
    const float handed = dot(normal, cross(across, down)) < 0.0 ? -1.0 : 1.0;
    const vec3  tangent = (down_side * uv_across.x + across_side * uv_down.x) * handed;
    const vec3  bitangent = (down_side * uv_across.y + across_side * uv_down.y) * handed;
    const float largest = max(dot(tangent, tangent), dot(bitangent, bitangent));
    if (largest <= 1e-20) {
        return normal;
    }
    const float scale = inversesqrt(largest);
    // Red and green alone (BC5 holds no more), blue worked out: a picture's own blue is the same for a map of unit normals.
    const vec2  slope = textureGrad(detail_normal, uv, uv_across, uv_down).xy * 2.0 - 1.0;
    vec3        tilt = vec3(slope, sqrt(max(1.0 - dot(slope, slope), 0.0)));
    tilt.xy *= object.detail.x;
    const vec3 tilted = mat3(tangent * scale, bitangent * scale, normal) * tilt;
    const float tilted_length = length(tilted);
    return tilted_length > 1e-6 ? tilted / tilted_length : normal;
}

// A path's surface frame, in the eye's space: the eye's units for each unit of u and of v along it, and its normal, facing the eye. False where it
// has none (no place in the eye's space, or a triangle seen edge on). From the triangle's place and uvs across the screen, as the normal map's;
// derivatives given before any branch.
bool PathFrame(vec3 place_across, vec3 place_down, vec2 uv_across, vec2 uv_down, out vec3 along_u, out vec3 along_v, out vec3 normal) {
    along_u = vec3(0.0);
    along_v = vec3(0.0);
    normal = vec3(0.0);
    const float determinant = uv_across.x * uv_down.y - uv_across.y * uv_down.x;
    if ((object.flags & kObjectPathDepth) == 0u || abs(determinant) < 1e-12 || length(v_eye) < 1e-6) {
        return false;
    }
    along_u = (place_across * uv_down.y - place_down * uv_across.y) / determinant;
    along_v = (place_down * uv_across.x - place_across * uv_down.x) / determinant;
    normal = cross(along_u, along_v);
    const float normal_length = length(normal);
    if (normal_length < 1e-12) {
        return false;
    }
    normal /= normal_length;
    if (dot(normal, v_eye) > 0.0) {
        normal = -normal;
    }
    return true;
}

// How far in uvs a step along the surface is (sideways, in the eye's space).
vec2 PathUv(vec3 sideways, vec3 along_u, vec3 along_v) {
    const float uu = dot(along_u, along_u);
    const float uv_ = dot(along_u, along_v);
    const float vv = dot(along_v, along_v);
    const float gram = uu * vv - uv_ * uv_;
    if (abs(gram) < 1e-20) {
        return vec2(0.0);
    }
    const float su = dot(sideways, along_u);
    const float sv = dot(sideways, along_v);
    return vec2(vv * su - uv_ * sv, uu * sv - uv_ * su) / gram;
}

#ifdef PROJECT
// How nearly the ground under a path must face as the path does, the cosine between them: slopes under a flat piece, not walls.
const float kPathFacing = 0.6;

// The scene's depth at a pixel, in the eye's space, through the unjittered projection: true of its distance along the eye's z, its place across
// the picture half a pixel out at most.
vec3 PathDepthPoint(ivec2 pixel, vec2 size) {
    const float depth = texelFetch(scene_depth, pixel, 0).r;
    const vec4  eye = point_lights.inverse_projection * vec4((vec2(pixel) + 0.5) / size * 2.0 - 1.0, depth, 1.0);
    return eye.xyz / eye.w;
}

// The nearer of a pixel's two neighbours' steps, one way: across the edge of something standing on the ground, the far side is the ground's.
vec3 PathDepthStep(vec3 centre, ivec2 pixel, ivec2 way, ivec2 last, vec2 size) {
    const vec3 ahead = PathDepthPoint(clamp(pixel + way, ivec2(0), last), size) - centre;
    const vec3 behind = centre - PathDepthPoint(clamp(pixel - way, ivec2(0), last), size);
    return abs(ahead.z) < abs(behind.z) ? ahead : behind;
}

// A path's ground laid onto the ground under it: the ground at this pixel is the scene's depth here, and the picture is moved to where that
// ground lies along the path's plane, so the path lies on its bumps and slopes and never hovers over it. What stands further off the plane than
// object.detail.w (a step, a bridge over it), or faces another way than the path (a wall, a post's side), isn't the ground under the path:
// false, left as it is. The ground pass's own draws (the ground and the parts placed on it) are all that's in the depth when it's drawn
// (OrderPlan), so feet, the grass and characters aren't laid over; a placed part's level face near the path's plane is.
bool PathProject(inout vec2 uv, inout vec3 at, vec3 along_u, vec3 along_v, vec3 normal) {
    const vec2  size = vec2(textureSize(scene_depth, 0));
    const ivec2 pixel = ivec2(gl_FragCoord.xy);
    const ivec2 last = ivec2(size) - 1;
    const vec3  centre = PathDepthPoint(pixel, size);
    // On the path's own ray (this pixel's, as it was drawn, jittered): the depth's distance along it alone, which the jitter doesn't move.
    if (abs(at.z) < 1e-6 || any(isnan(centre)) || any(isinf(centre))) {
        return false;
    }
    const vec3  ground = at * (centre.z / at.z);
    const vec3  offset = ground - at;
    const float off_plane = dot(offset, normal);
    if (abs(off_plane) > object.detail.w) {
        return false;
    }
    const vec3 faces = cross(PathDepthStep(centre, pixel, ivec2(1, 0), last, size), PathDepthStep(centre, pixel, ivec2(0, 1), last, size));
    if (abs(dot(faces, normal)) < kPathFacing * length(faces)) {
        return false;
    }
    uv += PathUv(offset - normal * off_plane, along_u, along_v);
    at = ground;
    return true;
}
#endif

// A path's ground seen with depth (kObjectPath): where the eye's ray, entering the surface at uv (at, in the eye's space), meets the path map's
// ground below it (parallax occlusion mapping), object.detail.z deep at the most (where the map's red is 0). The surface stays where it is, so
// feet and silhouettes don't move.
vec2 PathParallax(vec2 uv, vec3 at, vec3 along_u, vec3 along_v, vec3 normal, vec2 uv_across, vec2 uv_down) {
    const vec3  view = normalize(at);
    const float facing = -dot(view, normal);
    // At a grazing look the march would stretch far across the picture: the depth fades out as the surface turns edge on.
    const float depth = object.detail.z * smoothstep(0.08, 0.3, facing);
    if (depth <= 0.0) {
        return uv;
    }
    // Where the ray has gone sideways, along the surface, by the time it's the full depth down, in uvs.
    const vec2  reach = PathUv(view * (depth / facing) + normal * depth, along_u, along_v);
    const int   steps = int(mix(16.0, 6.0, facing));
    float       before_depth = 0.0;
    float       before_ground = 1.0 - textureGrad(path_map, uv, uv_across, uv_down).r;
    for (int step = 1; step <= steps; step++) {
        const float now = float(step) / float(steps);
        const float ground = 1.0 - textureGrad(path_map, uv + reach * now, uv_across, uv_down).r;
        if (now >= ground) {
            // Between the last step above the ground and this one below, where the ray crossed it.
            const float above = before_ground - before_depth;
            const float below = now - ground;
            const float crossed = mix(before_depth, now, above / max(above + below, 1e-6));
            return uv + reach * crossed;
        }
        before_depth = now;
        before_ground = ground;
    }
    return uv + reach;
}

// How much of the ambient its occlusion map lets reach this pixel (kObjectDetailOcclusion), then its roughness's share there where the map's green
// holds it (kObjectRoughnessMap): 1 without; then, in such a map (glTF's occlusion, roughness and metal in one picture), its blue: a leaf's
// thickness where a plant has it in place of the metal plants never are (0, thin, without). Its derivatives are taken where every pixel of the
// quad runs this.
vec3 MapSurface() {
    const vec2 uv = v_uv * object.detail.y;
    const vec2 across = dFdx(uv);
    const vec2 down = dFdy(uv);
    const vec3 map = (object.flags & kObjectDetailOcclusion) != 0u ? textureGrad(detail_occlusion, uv, across, down).rgb : vec3(1.0, 1.0, 0.0);
    const bool packed = (object.flags & kObjectRoughnessMap) != 0u;
    return vec3(map.r, packed ? map.g : 1.0, packed ? map.b : 0.0);
}

float MapOcclusion() {
    return MapSurface().x;
}

// The game's light on a lit mesh, for this pixel: the ambient, and each light by how squarely the surface faces it, in the game's units (1 is the art's
// own brightness), summed in the display's encoding as the game summed it.
vec3 Light() {
    const vec3 normal = Normal();
    vec3       light = vec3(0.0);
    for (uint i = 0u; i < min(object.light_count & 0xFFu, 4u); i++) {
        light += max(dot(normal, -object.light_direction[i].xyz), 0.0) * object.light_color[i].rgb;
    }
    return object.ambient.rgb * object.ambient_tint.rgb * MapOcclusion() * v_occlusion + light * object.tint.rgb;
}

// How much of the ambient falls on a surface facing this way (SceneLight): what faces up or sideways gets the ambient itself, as the game lit it,
// what faces down less, to the ground's share facing straight down. Facing up it once got more, the ground a third above the game's (the owner's
// look, 2026-11-17). Alike from every side where the scene has no up.
float Hemisphere(vec3 normal) {
    const vec3  up = object.hemisphere.xyz;
    const float ground = object.hemisphere.w;
    if (dot(up, up) < 0.5) {
        return 1.0;
    }
    return mix(1.0, ground, clamp(-dot(normal, up), 0.0, 1.0));
}

// The point lights falling on this pixel (lights.glsl), those of its own cell: each as modern games light it, falling off with the square of the distance
// and eased to nothing at its range (as Frostbite's and Unreal's are), never brighter than at its own size, and with the cosine of the angle it strikes at.
// The draw's tint colours it as it does the game's lights.
vec3 PointLight(vec3 normal) {
    if ((object.flags & kObjectPointLights) == 0u) {
        return vec3(0.0);
    }
    const vec3 facing = mat3(point_lights.view) * normal;
    const uint first = ClusterAt(v_cluster) * kClusterStride;
    const uint count = min(point_lights.clusters[first], kClusterStride - 1u);
    vec3       light = vec3(0.0);
    for (uint i = 0u; i < count; i++) {
        const uint  index = point_lights.clusters[first + 1u + i];
        const vec4  place = point_lights.lights[index * 2u];
        const vec4  colour = point_lights.lights[index * 2u + 1u];
        const vec3  towards = place.xyz - v_eye;
        const float distance2 = dot(towards, towards);
        const float reach = distance2 / (place.w * place.w);
        if (reach >= 1.0) {
            continue;
        }
        const float eased = (1.0 - reach * reach) * (1.0 - reach * reach);
        const float falloff = eased / max(distance2, colour.w);
        const float cosine = distance2 > 0.0 ? max(dot(facing, towards * inversesqrt(distance2)), 0.0) : 1.0;
        light += colour.rgb * (falloff * cosine);
    }
    return light * object.tint.rgb;
}

// One cascade's say for a pixel: the share of the sun reaching it, or a negative where the cascade doesn't cover it.
float CascadeReaches(int cascade, vec3 facing) {
    const vec4 at = point_lights.shadow[cascade] * vec4(v_eye + facing * (point_lights.shadow_texel[cascade] * 1.5), 1.0);
    const vec2 uv = at.xy * 0.5 + 0.5;
    if (!(all(greaterThanEqual(uv, vec2(0.0))) && all(lessThanEqual(uv, vec2(1.0))) && at.z <= 1.0)) {
        return -1.0;
    }
    const float step_ = 1.0 / float(textureSize(shadow_map, 0).x);
    float       reached = 0.0;
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            reached += texture(shadow_map, vec4(uv + vec2(x, y) * step_, float(cascade), at.z));
        }
    }
    return reached / 9.0;
}

// How much of the sun's light reaches this pixel, 0 to 1: its cascade's shadow map compared across nine places a texel apart, each filtered between
// its four nearest texels, so a shadow's edge is soft. The pixel is moved a texel or so off its surface first, so a surface doesn't shadow itself.
// Over the last part of a cascade it fades into the next one out, so a small shadow sharp in the near cascade and lost in the coarser one doesn't
// appear all at once as the eye comes near (the owner, 2026-12-09: the forest's ivy's shadows popped in). Past the shadow distance, and outside the
// scene, all of it; shadows fade out over the last tenth. Covered says how far the shadow map speaks for the pixel, 0 to 1: none where it gives all
// of it for want of a shadow map there, easing to none over that last tenth.
const float kCascadeBlend = 0.2; // the share of a cascade, at its far end, over which it fades into the next
float SunReaches(vec3 facing, out float covered) {
    covered = 0.0;
    if ((object.flags & kObjectInScene) == 0u || point_lights.shadows == 0u) {
        return 1.0;
    }
    const float distance_ = v_cluster.z;
    if (!(distance_ < point_lights.shadow_far.w)) {
        return 1.0;
    }
    // Its slice's cascade, or where that doesn't reach it (a far cascade kept from the tick's first playing, the camera moved since), the next out.
    int   cascade = distance_ <= point_lights.shadow_far.x ? 0 : distance_ <= point_lights.shadow_far.y ? 1 : 2;
    float reached = -1.0;
    for (; cascade < 3; cascade++) {
        reached = CascadeReaches(cascade, facing);
        if (reached >= 0.0) {
            break;
        }
    }
    if (reached < 0.0) {
        return 1.0;
    }
    // Near a cascade's far end, the next one out's say blended in.
    if (cascade < 2) {
        const float end = cascade == 0 ? point_lights.shadow_far.x : point_lights.shadow_far.y;
        const float begin = cascade == 0 ? 0.0 : point_lights.shadow_far.x;
        const float into = smoothstep(end - kCascadeBlend * (end - begin), end, distance_);
        if (into > 0.0) {
            const float next = CascadeReaches(cascade + 1, facing);
            if (next >= 0.0) {
                reached = mix(reached, next, into);
            }
        }
    }
    const float fade = smoothstep(point_lights.shadow_far.w * 0.9, point_lights.shadow_far.w, distance_);
    covered = 1.0 - fade;
    return mix(reached, 1.0, fade);
}

// How much of the light that casts no real shadow reaches this pixel, 0 to 1 (step 9): the frame's ambient occlusion, worked out at half the screen's size, taken from the four
// texels around the pixel by how near each lies to the pixel's own eye distance as well as by where, so it doesn't bleed across an edge. Where none lies
// near, the pixel isn't in the solid world the occlusion was made from (glass, or something posed differently): all of it.
float OcclusionReaches() {
    if ((surface.flags & kOccluded) == 0u || (object.flags & kObjectOccluded) == 0u) {
        return 1.0;
    }
    // The blur's texel i stands for the half-size picture's point i, not its middle (occlusion_blur.frag's 4 by 4 is centred so).
    const vec2  at = gl_FragCoord.xy * 0.5;
    const ivec2 corner = ivec2(floor(at));
    const vec2  along = at - vec2(corner);
    const ivec2 last = textureSize(occlusion, 0) - 1;
    const float distance_ = max(v_cluster.z, 1e-3);
    float       reaching = 0.0;
    float       weights = 0.0;
    float       nearest = 1e30;
    for (int i = 0; i < 4; i++) {
        const ivec2 offset = ivec2(i & 1, i >> 1);
        const vec2  texel = texelFetch(occlusion, clamp(corner + offset, ivec2(0), last), 0).rg;
        const vec2  share = mix(1.0 - along, along, vec2(offset));
        const float apart = abs(texel.g - distance_) / distance_;
        const float weight = (share.x * share.y + 1e-3) / (apart + 0.01);
        nearest = min(nearest, apart);
        reaching += texel.r * weight;
        weights += weight;
    }
    return nearest < 0.1 ? reaching / weights : 1.0;
}

// How much of the ambient and the scene's lights the contact shadows leave this pixel, 0 to 1: under each, a squat ellipsoid standing on the ground
// (its radius along the ground, seven tenths of that up and down), the most right under it and easing softly to nothing at its edge, less on what doesn't face up. Several
// darken as one: each takes its share of what the others left.
float ContactReaches(vec3 facing) {
    if ((object.flags & kObjectContact) == 0u || point_lights.contact_count == 0u) {
        return 1.0;
    }
    const vec3  up = point_lights.up.xyz;
    const float facing_up = clamp(dot(facing, up), 0.0, 1.0);
    float       reaching = 1.0;
    for (uint i = 0u; i < min(point_lights.contact_count, kMostContacts); i++) {
        const vec4  place = point_lights.contacts[i * 2u];
        const vec3  from = v_eye - place.xyz;
        const float rise = dot(from, up);
        const vec3  along = from - up * rise;
        const float spread = dot(along, along) / (place.w * place.w) + rise * rise / (0.5 * place.w * place.w);
        if (spread >= 1.0) {
            continue;
        }
        const float soft = 1.0 - spread;
        reaching *= 1.0 - point_lights.contacts[i * 2u + 1u].x * soft * sqrt(soft) * mix(0.3, 1.0, facing_up);
    }
    return reaching;
}

// The light falling on this pixel in linear light, as modern games light (the owner's direction of 2026-11-13): the ambient, and each light an intensity
// falling off with the cosine of the angle it strikes at, all added as light adds. Each of the game's lights becomes the intensity that makes a surface
// facing it squarely, the ambient with it, as bright as the game made it (its own sum, decoded), and the ambient the game's, decoded, coming more from
// above than below (Hemisphere). Where its surroundings close it in (OcclusionReaches), less of every light that casts no real shadow reaches it:
// the ambient, a fire's or a lamp's, and a light the sun's shadow map doesn't shade. Indoors and by torchlight, where those lights are most of
// the light, occlusion taking the ambient alone barely showed (the owner's look, 2026-11-17); the sun's light keeps to its real shadow.
// A plant's leaves (kObjectFoliage, a prototype): light from just behind a leaf still reaches its face (wrapped), some of what falls on its back
// comes through it, and the occlusion that closes it in counts a part, as leaves let light between them where a wall wouldn't.
const float kFoliageWrap = 0.5;
const float kFoliageThrough = 0.35;
const float kFoliageOcclusion = 0.35;
// A volume of leaves (kObjectVolume, a generated crown) takes three fifths of the occlusion, the frame's and its own (how deep in the crown a leaf is),
// and its own half on the sun's light as well where the sun's shadow map stands for the occlusion, the leaves shading each other where the
// map is too coarse to.
const float kVolumeOcclusion = 0.6;
const float kVolumeSelfShade = 0.5;
// Light passing through a leaf towards the eye (forward scattering): a leaf between the eye and a light glows, the more the straighter it
// looks into the light, where the light reaches it (a crown's sunlit rim, not its shaded heart).
const float kFoliageScatter = 0.6;
const float kFoliageScatterFocus = 6.0;
// A non-metal's reflectance looking straight at it (glTF's metallic-roughness model: 4%), more at a grazing angle.
const float kSpecularReflectance = 0.04;
// A leaf's highlight: how much of a smooth non-metal's (a generated plant's leaves), and how much of its rise at a grazing look (every leaf and
// blade, grass too).
const float kLeafSheen = 0.6;
const float kLeafTint = 0.7;
const float kLeafGrazing = 0.2;
// The least spread a highlight takes (GGX's alpha, roughness squared): a map's near-mirror texels would flicker as single bright pixels.
const float kLeastSpread = 0.03;

// A directional light's highlight off a surface (kObjectSpecular; lamps and fires make none): GGX, as glTF's metallic-roughness model lights a non-metal, for its normal facing the eye,
// the way the eye looks at it and the way to the light. In the units the diffuse light is in here (the art's colour times a light's intensity
// times its cosine, with no 1/pi), so the distribution leaves out its pi.
float Highlight(vec3 normal, vec3 from_eye, vec3 to_light, float roughness, bool leaf) {
    const vec3  to_eye = -from_eye;
    const float n_l = dot(normal, to_light);
    const float n_v = dot(normal, to_eye);
    if (n_l <= 0.0 || n_v <= 0.0) {
        return 0.0;
    }
    const vec3  halfway = normalize(to_light + to_eye);
    const float n_h = max(dot(normal, halfway), 0.0);
    const float a = max(roughness * roughness, kLeastSpread);
    const float a2 = a * a;
    const float spread = n_h * n_h * (a2 - 1.0) + 1.0;
    const float distribution = a2 / (spread * spread);
    const float k = 0.5 * a;
    const float visibility = 0.25 / ((n_l * (1.0 - k) + k) * (n_v * (1.0 - k) + k));
    const float grazing = (1.0 - kSpecularReflectance) * pow(1.0 - max(dot(halfway, to_eye), 0.0), 5.0);
    const float fresnel = kSpecularReflectance + (leaf ? kLeafGrazing : 1.0) * grazing;
    return distribution * visibility * fresnel * n_l;
}

vec3 LinearLight(out vec3 highlight) {
    // The ambient and each light's intensity come worked out for the draw (ObjectConstants), the same for all its pixels.
    const vec3 map = MapSurface();
    // The surface's own facing, from its place across the screen (its derivatives here, while every pixel of the quad runs this).
    const vec3 face_eye = cross(dFdx(v_eye), dFdy(v_eye));
    const bool foliage = (object.flags & kObjectFoliage) != 0u;
    // Light through a leaf, as much as its thickness lets: a thin blade's glows, its midrib's and a twig's hardly (the plant's map's blue).
    const float through = kFoliageThrough * (1.0 - map.z);
    // Which way the eye looks at the pixel, in the light's space, for leaves' sides, the light passing through them and the highlights (only where
    // its place is known).
    const bool placed = (object.flags & kObjectInScene) != 0u && dot(v_eye, v_eye) > 0.0;
    const vec3 from_eye = placed ? normalize(transpose(mat3(point_lights.view)) * v_eye) : vec3(0.0);
    // A generated plant's leaf (a volume's) is seen from either side, each lit as the side it is: its normal turned to the eye. Else a leaf seen
    // from behind, lit from the eye's side, took that light as passing through it, dim, under a highlight as bright as its front's. Grass keeps
    // its blades' own normals, which it's lit by.
    const vec3 surface_normal = Normal();
    const bool two_sided = foliage && (object.flags & kObjectVolume) != 0u;
    const vec3 normal = two_sided && placed && dot(surface_normal, from_eye) > 0.0 ? -surface_normal : surface_normal;
    // Each light the sun's (marked shadowed) reaches the pixel only as much as the sun's shadow map lets it.
    const uint  shadowed = object.light_count >> 8;
    const bool  any_shadowed = shadowed != 0u && (object.flags & kObjectInScene) != 0u;
    float       covered = 0.0;
    float       sun = any_shadowed ? SunReaches(mat3(point_lights.view) * normal, covered) : 1.0;
    // A surface turned away from the sun (its own face, whatever its smoothed normals say: the game's maps round a ledge's edge into its face)
    // takes no shadow where the world doesn't cast its own (the dungeons' maps cast only below a height): its shadow map lookup runs back
    // through the solid ground behind it and finds what stands there, vines rooted behind a ledge striping its face (the owner, 2026-12-09,
    // with the game's own cards as with the pack's).
    // Not a character's (kObjectContact): a coarse model's smoothed normals past its shadow line want its own shadow.
    if (any_shadowed && placed && !foliage && (object.flags & kObjectContact) != 0u && point_lights.world_casts == 0u && dot(face_eye, face_eye) > 1e-20) {
        const vec3  facing_eye = dot(face_eye, v_eye) > 0.0 ? -face_eye : face_eye;
        const vec3  face = normalize(transpose(mat3(point_lights.view)) * facing_eye);
        const float to_sun = dot(face, -object.light_direction[findLSB(shadowed)].xyz);
        sun = mix(1.0, sun, smoothstep(-0.05, 0.05, to_sun));
    }
    // The contact shadows hold what stands there to the ground only where the sun's shadow map doesn't: past the shadow distance, or with no shadow
    // map. Where it reaches, what stands there casts its real shadow, and a contact shadow beside it read as a dark disc round the feet, in full sun
    // (taking the sun's light) and at dawn and night (the sky's ambient then most of the light) alike (the owner's looks, 2026-11-16). They take from
    // the ambient and the scene's lights, never from a fire's or a lamp's close by.
    const float contact = covered < 1.0 ? mix(ContactReaches(normalize(mat3(point_lights.view) * normal)), 1.0, covered) : 1.0;
    // The occlusion baked from its own model's shape where it has it (kObjectVertexOcclusion), the frame's where that closes it in more: a corner
    // both see is darkened once.
    const bool  volume = foliage && (object.flags & kObjectVolume) != 0u;
    const float occluded = foliage ? mix(1.0, min(OcclusionReaches(), v_occlusion), volume ? kVolumeOcclusion : kFoliageOcclusion)
                                   : min(OcclusionReaches(), v_occlusion);
    const float self_shade = volume ? mix(1.0, v_occlusion, kVolumeSelfShade) : 1.0;
    const bool scatters = foliage && placed;
    // Its highlights: off the side facing the eye (a leaf's either side), at its roughness.
    const bool  shines = placed && (object.flags & kObjectSpecular) != 0u && dot(normal, normal) > 0.0;
    const vec3  shining = dot(normal, from_eye) > 0.0 ? -normal : normal;
    const float roughness = clamp(object.surface.y * map.y, 0.0, 1.0);
    highlight = vec3(0.0);
    // A generated plant's leaf's sheen: weaker than a smooth non-metal's at a grazing look (its waxy, uneven skin), less where its picture's
    // creases close it in. Grass keeps its own (kGrassSpecular).
    const float sheen = two_sided ? kLeafSheen * map.x : 1.0;
    const float sky = foliage ? mix(Hemisphere(normal), Hemisphere(-normal), through) : Hemisphere(normal);
    vec3        light = object.linear_ambient.rgb * sky * occluded * contact * map.x;
    // The sun's light, where its shadow map shades it and the world's own surfaces cast in it, takes only its shadow; past it, or where only what
    // stands and moves casts (a room, its stools and counter casting nothing), the occlusion as other lights do.
    const float sun_occluded = sun * contact * mix(occluded, 1.0, point_lights.world_casts != 0u ? covered : 0.0);
    for (uint i = 0u; i < min(object.light_count & 0xFFu, 4u); i++) {
        // The crown's own shade on the sun where the sun's light leaves out the occlusion (which holds it), so it's never taken twice.
        const float reaches = ((shadowed >> i) & 1u) != 0u ? sun_occluded * mix(1.0, self_shade, point_lights.world_casts != 0u ? covered : 0.0)
                                                           : contact * occluded;
        const float facing = dot(normal, -object.light_direction[i].xyz);
        float       lit = foliage ? max((facing + kFoliageWrap) / (1.0 + kFoliageWrap), 0.0) + through * max(-facing, 0.0) : max(facing, 0.0);
        if (scatters) {
            lit += kFoliageScatter * (1.0 - map.z) * pow(max(dot(from_eye, -object.light_direction[i].xyz), 0.0), kFoliageScatterFocus);
        }
        light += lit * object.linear_light[i].rgb * reaches;
        if (shines) {
            highlight += sheen * object.surface.x * Highlight(shining, from_eye, -object.light_direction[i].xyz, roughness, foliage) *
                         object.linear_light[i].rgb * reaches;
        }
    }
    return light + PointLight(normal) * occluded;
}
#endif

#ifdef REFRACT

// Water as real water (the owner, 2026-11-15: "more like real water ... in a PBR like way", "a slight shift to a fantasy blue if the water is too dull
// and grey"). What's behind is seen through it, taken by the water as it goes, more the deeper it is, and lit water's own colour scattered back in its
// place; over it, what it reflects, as much as the angle it's seen at says (Fresnel). The game's tint is the water's colour where it gives one; where it's
// grey (the towns' water is a clear 128), a fantasy blue.
const float kWaterF0 = 0.02;                                 // water's reflectance seen square on
const float kPatternShare = 0.35;                            // how much of a water's own pattern is laid over it (kObjectWaterPattern)
const float kPatternBend = 40.0;                             // how far its brightness's slope bends what's seen through it, in pixels a unit
const vec3  kFantasyBlue = vec3(0.020, 0.110, 0.230);       // in linear light: what deep water scatters back, lit as brightly as the sky
const vec3  kWaterTakes = vec3(0.045, 0.016, 0.009);        // how much of each channel water takes over a unit, at a clarity of 40: red first

// The water's projection and its inverse, carried in its unused light slots (ObjectConstants, for refracting draws).
mat4 WaterUnproject() {
    return mat4(object.light_direction[0], object.light_direction[1], object.light_direction[2], object.light_direction[3]);
}

mat4 WaterProject() {
    return mat4(object.light_color[0], object.light_color[1], object.light_color[2], object.light_color[3]);
}

// Where what's at this place on the screen, at this depth, is in the eye's space. Nothing drawn (depth's clear) is far off.
vec3 EyeAt(vec2 at, float depth) {
    const vec4 eye = WaterUnproject() * vec4(at * 2.0 - 1.0, depth, 1.0);
    return abs(eye.w) > 1e-7 ? eye.xyz / eye.w : vec3(0.0, 0.0, 1e6);
}

// How far along the eye's axis what's at this place on the screen, at this depth, is: two rows of the inverse, for the reflection's march.
float EyeDepthAt(vec2 at, float depth) {
    const mat4  unproject = WaterUnproject();
    const vec4  ndc = vec4(at * 2.0 - 1.0, depth, 1.0);
    const float w = dot(vec4(unproject[0].w, unproject[1].w, unproject[2].w, unproject[3].w), ndc);
    return abs(w) > 1e-7 ? abs(dot(vec4(unproject[0].z, unproject[1].z, unproject[2].z, unproject[3].z), ndc) / w) : 1e6;
}

// The screen as drawn before the water, at a place, in linear light. Read at its own size: the reflection's reads come from a loop, where a filter's
// footprint isn't known.
vec3 SeenAt(vec2 at) {
    const vec3 seen = textureLod(albedo, at, 0.0).rgb;
    return (surface.flags & kTexelLinear) != 0u ? seen : Decode(seen);
}

// Small waves on the water's own plane, as a calm lake's (the owner, 2026-11-15: the flat surface read as a mirror, and the game's coarse ripple grid
// showed its polygons): each a direction, its wavelength in metres, and its steepness, the most its slope reaches.
// Their directions turn by the golden angle and their lengths by an uneven step, so they never fall into a repeating pattern. They move as deep
// water's do, the longer the faster, slowed for a lake, and rise and fall together in slow gusts. Their slope on the plane, faded where a pixel covers
// too much of a wave to show it.
const vec4 kWaves[8] = vec4[8](vec4(0.955, 0.296, 2.60, 0.034), vec4(-0.904, 0.427, 1.70, 0.031), vec4(0.378, -0.926, 1.13, 0.028),
                               vec4(0.347, 0.938, 0.75, 0.025), vec4(-0.889, -0.457, 0.50, 0.022), vec4(0.965, -0.263, 0.33, 0.019),
                               vec4(-0.533, 0.846, 0.22, 0.016), vec4(-0.178, -0.984, 0.15, 0.013));
const float kWaveGravity = 9.8;    // metres a second squared, for how fast waves of each length move
const float kWaveCalm = 0.6;       // a lake's waves, slower than the open sea's
const float kWaveBend = 0.04;      // how far the waves bend what's seen through them, for each unit of slope at full depth: the eye's distance times this
const float kWaveBendDepth = 0.8;  // the depth of water, in metres, that bends what's seen through it fully
const float kWaveMirror = 0.3;     // how far the waves sway what the planar reflection shows, for each unit of slope: the eye's distance times this

vec2 WaveSlope(vec2 at, float footprint) {
    const float time = object.world_u.x;
    vec2        slope = vec2(0.0);
    for (int i = 0; i < 8; i++) {
        const vec4  wave = kWaves[i];
        const float k = 6.2831853 / wave.z;
        const float shown = 1.0 - smoothstep(0.15, 0.4, footprint / wave.z);
        const float phase = dot(wave.xy, at) * k - time * kWaveCalm * sqrt(kWaveGravity * k) + float(i) * 1.7;
        slope += wave.xy * (wave.w * shown * cos(phase));
    }
    const float gust = 0.7 + 0.3 * sin(at.x * 0.31 + time * 0.11) * sin(at.y * 0.27 - time * 0.07);
    return slope * gust;
}

// The frame on the screen, 0 to 1: left, top, right, bottom. Letterboxed, the bars around it aren't the world.
vec4 WaterFrame() {
    return (object.flags & kObjectWater) != 0u ? object.world_v : vec4(0.0, 0.0, 1.0, 1.0);
}

// The sky as the frame drew it, along the top of the frame, in linear light: what water reflects where its reflection leaves the screen, and what
// lights it. Not the fog's colour: fog that never fully reaches its colour leaves the sky drawn darker, and reflecting the brighter colour veiled
// what's under the water (STEP10_PLAN.md). Looking down on water, the top of the frame is the water's own bed: a quarter of the fog's colour, as
// measured, is the least the sky is taken to be.
const float kSkyOfFog = 0.25;

vec3 SkyDrawn() {
    const vec4 frame = WaterFrame();
    vec3       sum = vec3(0.0);
    for (int i = 0; i < 8; i++) {
        sum += SeenAt(vec2(mix(frame.x, frame.z, (float(i) + 0.5) / 8.0), mix(frame.y, frame.w, 0.01)));
    }
    return max(sum / 8.0, Decode(clamp(surface.fog_color.rgb, 0.0, 1.0)) * kSkyOfFog);
}

// What a reflection finds nowhere else, looking along a direction in the eye's space: the generic environment (sky_cube.comp), turned into the
// world's directions by the eye's turn (its water's linear light's slots); without one, the sky as the frame drew it.
vec3 Environment(vec3 along, vec3 sky) {
    if ((surface.water_flags & kWaterEnvironment) == 0u) {
        return sky;
    }
    const mat3 eye_to_world = mat3(object.linear_light[0].xyz, object.linear_light[1].xyz, object.linear_light[2].xyz);
    return textureLod(environment, eye_to_world * along, 0.0).rgb;
}

// The water's colour at this pixel, in linear light, from what's behind it (behind_at, already shifted by the game's ripple) and that ripple's shift.
vec3 Water(vec2 behind_at, vec2 ripple) {
    const vec2 size = vec2(textureSize(scene_depth, 0));
    const vec2 here = gl_FragCoord.xy / size;
    const vec3 eye = EyeAt(here, gl_FragCoord.z);
    const vec3 to_eye = normalize(-eye);
    // The plane's own facing, from its pixels' places; seen too nearly edge on to tell, facing the eye.
    const vec3 eye_dx = dFdx(eye);
    const vec3 eye_dy = dFdy(eye);
    const vec3 across = cross(eye_dx, eye_dy);
    vec3       flat_normal = dot(across, across) > 1e-20 ? normalize(across) : to_eye;
    if (dot(flat_normal, to_eye) < 0.0) {
        flat_normal = -flat_normal;
    }
    // The waves, on the plane through the water's place in the world in metres (mesh.vert), two axes across it: where each axis lies in the eye's
    // space comes from how the world's place and the eye's change across the pixel, so nothing more need be passed. Their length is the eye's units
    // in a metre.
    vec3        normal = flat_normal;
    float       eye_per_metre = 1.0;
    const vec3  place = v_normal;
    const vec3  place_dx = dFdx(place);
    const vec3  place_dy = dFdy(place);
    const vec3  plane_across = cross(place_dx, place_dy);
    if ((object.flags & kObjectWater) != 0u && dot(plane_across, plane_across) > 1e-20) {
        const vec3  plane = normalize(plane_across) * (plane_across.y < 0.0 ? -1.0 : 1.0);
        const vec3  axis_u = normalize(cross(plane, abs(plane.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)));
        const vec3  axis_v = cross(plane, axis_u);
        const vec2  a = vec2(dot(place_dx, axis_u), dot(place_dx, axis_v));
        const vec2  b = vec2(dot(place_dy, axis_u), dot(place_dy, axis_v));
        const float det = a.x * b.y - a.y * b.x;
        if (abs(det) > 1e-12) {
            const vec3 eye_u = (eye_dx * b.y - eye_dy * a.y) / det;
            const vec3 eye_v = (eye_dy * a.x - eye_dx * b.x) / det;
            const vec2 slope = WaveSlope(vec2(dot(place, axis_u), dot(place, axis_v)), max(length(a), length(b)));
            if (dot(eye_u, eye_u) > 1e-20 && dot(eye_v, eye_v) > 1e-20) {
                normal = normalize(flat_normal - slope.x * normalize(eye_u) - slope.y * normalize(eye_v));
                eye_per_metre = 0.5 * (length(eye_u) + length(eye_v));
            }
        }
    }
    const float facing = clamp(dot(normal, to_eye), 0.0, 1.0);
    const float fresnel = kWaterF0 + (1.0 - kWaterF0) * pow(1.0 - facing, 5.0);
    // The sky's light, as far as the frame shows it. It lights the water's own colour, and is what's reflected where the reflection leaves the screen.
    const vec3  sky = SkyDrawn();
    const float sky_light = max(dot(sky, vec3(0.2126, 0.7152, 0.0722)), 0.02);
    const vec3  tint = clamp(v_color.rgb, 0.0, 1.0);
    const bool  grey = max(tint.r, max(tint.g, tint.b)) - min(tint.r, min(tint.g, tint.b)) < 0.04;
    const vec3  own = grey ? kFantasyBlue : Decode(tint) * 0.25;
    const float takes = 40.0 / surface.water_clarity;
    // How much water lies between the surface and what's behind it.
    const float through = clamp(length(EyeAt(here, textureLod(scene_depth, here, 0.0).r)) - length(eye), 0.0, 1e4);
    // What's behind, bent by the waves as well as the game's ripple, the more the deeper it is; never from anything nearer than the water. The bend
    // is where the waves' tilt takes the surface's place on the screen, through the water's own projection, whichever way its eye's axes run.
    const mat4  project = WaterProject();
    const vec3  tilt = (normal - flat_normal) * length(eye) * kWaveBend * min(through / eye_per_metre / kWaveBendDepth, 1.0);
    const vec4  tilted = project * vec4(eye + tilt, 1.0);
    const vec4  untilted = project * vec4(eye, 1.0);
    const vec2  bend = tilted.w > 1e-4 && untilted.w > 1e-4 ? (tilted.xy / tilted.w - untilted.xy / untilted.w) * 0.5 : vec2(0.0);
    vec2        seen_at = clamp(behind_at + bend, vec2(0.0), vec2(1.0));
    if (textureLod(scene_depth, seen_at, 0.0).r > gl_FragCoord.z) {
        seen_at = behind_at;
    }
    // Seen through: what's behind, kept by how much water lies between, the water's own lit colour in what's taken.
    const vec3  kept = exp(-kWaterTakes * takes * through);
    // Lit by the sky, or where that's dark (a dungeon's black fog) by the light on what's under it, which reaches the water too.
    const vec3  behind = SeenAt(seen_at);
    const float lit = max(sky_light, 0.5 * dot(behind, vec3(0.2126, 0.7152, 0.0722)));
    const vec3  under = behind * kept + own * lit * (1.0 - kept);
    // Reflected. Planar: the scene drawn again from the camera mirrored in the water's plane, read where this pixel is, shifted by the waves' tilt and
    // the game's ripple. Otherwise a ray from the eye bounced off the water, marched over the screen's depth in growing steps until it passes behind
    // something drawn, which is what it sees, shifted by the ripple as what's behind is; leaving the screen first, the sky.
    const vec3  ray = reflect(-to_eye, normal);
    const vec3  missed = Environment(ray, sky);
    vec3        reflected = missed;
    const vec4  frame = WaterFrame();
    vec3        at = eye;
    float       step_length = 2.0;
    const bool  planar = (surface.water_flags & kWaterPlanar) != 0u;
    if (planar) {
        const vec4 swayed = project * vec4(eye + (normal - flat_normal) * length(eye) * kWaveMirror, 1.0);
        const vec2 sway = swayed.w > 1e-4 && untilted.w > 1e-4 ? (swayed.xy / swayed.w - untilted.xy / untilted.w) * 0.5 : vec2(0.0);
        const vec4 seen = textureLod(reflection, clamp(here + sway + ripple, frame.xy, frame.zw), 0.0);
        // Cleared clear: where the reflection drew nothing (what the game draws flat or blended isn't in it), the sky.
        // Filtered at its edges with the clear around it, its colour is taken back out of its coverage first, so edges against the sky aren't dark.
        const vec3 drawn = seen.rgb / max(seen.a, 1e-3);
        reflected = mix(missed, (surface.water_flags & kWaterReflectionLinear) != 0u ? drawn : Decode(drawn), clamp(seen.a * 4.0, 0.0, 1.0));
    }
    for (int i = 0; i < (planar ? 0 : 16); i++) {
        at += ray * step_length;
        step_length *= 1.4;
        const vec4 clip = project * vec4(at, 1.0);
        if (clip.w <= 1e-4) {
            break;
        }
        const vec2 on_screen = clip.xy / clip.w * 0.5 + 0.5;
        if (any(lessThan(on_screen, frame.xy)) || any(greaterThan(on_screen, frame.zw))) {
            // Leaving by the top, without the generic environment, what's above the frame there is likelier to be like what's at its edge than
            // the sky's average.
            if ((surface.water_flags & kWaterEnvironment) == 0u && on_screen.y < frame.y && on_screen.x >= frame.x && on_screen.x <= frame.z) {
                reflected = SeenAt(vec2(on_screen.x, mix(frame.y, frame.w, 0.01)));
            }
            break;
        }
        const float drawn = EyeDepthAt(on_screen, textureLod(scene_depth, on_screen, 0.0).r);
        const float travelled = abs(at.z);
        if (travelled > drawn && travelled - drawn < step_length * 2.0) {
            // Fading to the sky towards the screen's edges, where what's reflected would end at the edge.
            const vec2  edge = min(on_screen - frame.xy, frame.zw - on_screen) / max(frame.zw - frame.xy, vec2(1e-4));
            const float inside = smoothstep(0.0, 0.08, min(edge.x, edge.y));
            reflected = mix(missed, SeenAt(clamp(on_screen + ripple, vec2(0.0), vec2(1.0))), inside);
            break;
        }
    }
    return mix(under, reflected, fresnel);
}
#endif

void main() {
    vec4 color = v_color;
#ifdef MESH
    const bool lit = (object.flags & kObjectLit) != 0u;
    const bool linear_light = lit && (surface.flags & kLinearLight) != 0u;
    if (lit && !linear_light) {
        color.rgb = clamp(color.rgb * Light(), 0.0, kBrightest);
    }
    // Without a texture there's nothing to multiply: the colour is the surface.
    if (lit && (object.flags & kObjectTextured) == 0u) {
        color.rgb /= kBrightest;
    }
#endif
    if ((surface.flags & kTextured) != 0u) {
        vec2 uv = v_uv;
#ifdef REFRACT
        // Real water's place on the screen is where it's drawn, its ripple's shift added; the screen's place carried from its vertices would bend
        // with perspective across each triangle.
        const bool own_place = (object.flags & kObjectWater) != 0u;
        // A pattern of its own (a river's flowing texture): what's seen through the water is bent by its brightness's slope across the screen.
        const bool patterned = (object.flags & kObjectWaterPattern) != 0u;
        const vec4 pattern = patterned ? texture(water_pattern, v_uv) : vec4(0.0);
        // How flat it lies: lying flat, the pattern is only its colour (its smallest level, the picture's mean), bending nothing, so its tiles'
        // seams don't show on real water (the owner's, 2026-12-12); standing up, as a waterfall does, the falling water's picture as it is.
        const vec3  upright = cross(dFdx(v_normal), dFdy(v_normal));
        const float flat_ = patterned ? smoothstep(0.5, 0.9, dot(upright, upright) > 1e-20 ? abs(normalize(upright).y) : 1.0) : 0.0;
        const vec4  pattern_mean = patterned ? textureLod(water_pattern, v_uv, float(textureQueryLevels(water_pattern) - 1)) : vec4(0.0);
        const float pattern_light = dot(pattern.rgb, vec3(0.2126, 0.7152, 0.0722));
        const vec2 pattern_bend = patterned ? vec2(dFdx(pattern_light), dFdy(pattern_light)) * kPatternBend * (1.0 - flat_) / vec2(textureSize(scene_depth, 0))
                                            : vec2(0.0);
        if (own_place) {
            uv = gl_FragCoord.xy / vec2(textureSize(scene_depth, 0)) + v_ripple + pattern_bend;
        }
        // Water, drawn from a copy of what's behind it on the screen (its texture), shifted by the ripple: never from anything nearer than itself (depth
        // is reversed, nearer being more), which would pull a bank or a figure standing in front of the water into it. There, its own place.
        if (texture(scene_depth, uv).r > gl_FragCoord.z) {
            uv = gl_FragCoord.xy / vec2(textureSize(scene_depth, 0));
        }
        // Carried past white (kUnclipped, from the linear screen), what's behind keeps its light; the water's own tint saturates as the GS's did.
        if ((surface.flags & kUnclipped) != 0u) {
            color.rgb = min(color.rgb, vec3(1.0));
        }
#endif
#ifdef MESH
        // A path: seen with depth, the picture read where the eye's ray meets its ground, at the surface's own derivatives (the shift would jump them).
        const vec3 path_across = dFdx(v_eye);
        const vec3 path_down = dFdy(v_eye);
        const vec2 path_uv_across = dFdx(uv);
        const vec2 path_uv_down = dFdy(uv);
        const bool path = (object.flags & kObjectPath) != 0u;
        if (path) {
            vec3 along_u;
            vec3 along_v;
            vec3 path_normal;
            if (PathFrame(path_across, path_down, path_uv_across, path_uv_down, along_u, along_v, path_normal)) {
                vec3 at = v_eye;
#ifdef PROJECT
                if (!PathProject(uv, at, along_u, along_v, path_normal)) {
                    discard;
                }
#endif
                uv = PathParallax(uv, at, along_u, along_v, path_normal, path_uv_across, path_uv_down);
            }
#ifdef PROJECT
            else {
                discard; // tested against no depth: where it can't be laid on the ground, it would show through what's in front
            }
#endif
        }
        // Black that's clear is only black at the texture's own size: a mip level averages it into its neighbours.
        const bool keyed = (surface.flags & kNoTextureAlpha) != 0u && (surface.flags & kBlackIsClear) != 0u;
        vec4       texel = keyed ? textureLod(albedo, uv, 0.0) : path ? textureGrad(albedo, uv, path_uv_across, path_uv_down) : texture(albedo, uv);
#else
        // Flat, at the texture's own size, as the game drew it: a smaller level would blur its art and bleed an atlas's neighbours together.
        vec4 texel = textureLod(albedo, uv, 0.0);
#endif
        if ((surface.flags & kTexelLinear) != 0u) {
            texel.rgb = Encode(texel.rgb);
        }
        if ((surface.flags & kNoTextureAlpha) != 0u) {
            bool black = texel.r + texel.g + texel.b == 0.0;
            texel.a = (surface.flags & kBlackIsClear) != 0u && black ? 0.0 : surface.missing_alpha;
        } else if ((surface.flags & kKeepCoverage) != 0u) {
            // Each mip level averages a leaf's clear texels into it, and tested at its cut-off a cutout thins away with distance: a quarter
            // more alpha a level read keeps about as much of it as its own picture covers (a texture with one level reads level 0, unchanged).
            texel.a *= 1.0 + textureQueryLod(albedo, uv).x * 0.25;
        }
#ifdef MESH
        // Its edge soft and ragged, the grass's ground showing through it. A layer of earth with thickness: its bank darker at its foot, where it
        // meets the grass, with a light lip where it tops out; deeper ground in it a little darker, as the sky sees less of it.
        if (path) {
            const vec2 ground = textureGrad(path_map, uv, path_uv_across, path_uv_down).rg;
            texel.a = PathCoverage(ground.g, uv);
            texel.rgb *= PathShade(ground.r, ground.g);
        }
#endif
        color *= texel;
#ifdef MESH
        // A ground reaching over its neighbour along a line that wanders, not a fade: the band's alpha is how far across it a place is.
        if ((object.flags & kObjectEdgeNoise) != 0u) {
            color.a = EdgeCoverage(color.a / max(object.tint.a, 1e-4), v_ripple, (object.flags & kObjectEdgeNoiseLow) != 0u, texel.rgb) * object.tint.a;
        }
#endif
#ifdef REFRACT
        // As real water, wherever its clarity is given; with none, as the game drew it.
        if (surface.water_clarity > 0.0) {
            vec3 water = Water(uv, own_place ? v_ripple + pattern_bend : v_uv - gl_FragCoord.xy / vec2(textureSize(scene_depth, 0)));
            // The pattern laid over the water at a share, as the game drew it (its colour by the vertices', saturating), by its own alpha; whole where
            // the water stands upright, as a waterfall does, falling white water rather than a surface to see through.
            if (patterned) {
                const float share = mix(1.0, kPatternShare, flat_);
                const vec4  seen = mix(pattern, pattern_mean, flat_);
                water = mix(water, Decode(clamp(v_color.rgb * seen.rgb, 0.0, 1.0)), share * clamp(seen.a * v_color.a, 0.0, 1.0));
                // Lying flat, the water is whole, however the game blended it, as it already holds what's behind; upright, as see-through as the game
                // drew it.
                color.a = mix(clamp(v_color.a * pattern.a, 0.0, 1.0), 1.0, flat_);
            }
            color.rgb = Encode(water);
        }
#endif
    }
#ifdef DEPTH_ONLY
    // Foliage's depth pre-pass: its alpha test alone, nothing lit, nothing written but depth.
    if (!Passes(color.a)) {
        discard;
    }
    return;
#endif
#ifdef MESH
    // The art's colour (texel and vertex colour) in linear light, lit there, and encoded again, so the fog, light of its own and the screen's kind follow
    // as for everything else.
    if (linear_light) {
        vec3       highlight;
        const vec3 light = LinearLight(highlight);
        // A leaf's or a blade's highlight in its own colour as much as the light's: light through its waxy skin and back out of the leaf under
        // it (a low sun's on grass, else, read as a pale sheen of the sky's colour).
        const vec3 albedo = Decode(max(color.rgb, 0.0));
        const vec3 tint = (object.flags & kObjectFoliage) != 0u ? mix(vec3(1.0), albedo / max(max(albedo.r, max(albedo.g, albedo.b)), 1e-4), kLeafTint)
                                                                : vec3(1.0);
        color.rgb = Encode(albedo * light + highlight * tint);
    }
#endif
    if (!Passes(color.a)) {
        discard;
    }
#ifdef MESH
    // Drawn into water's reflection, nothing below the water's plane. After the texture's read, whose footprint needs every pixel of the quad.
    if (v_clip < 0.0) {
        discard;
    }
#endif
    if (surface.class_color.a > 0.0) {
        out_color = vec4(surface.class_color.rgb, (surface.flags & kSolidAlpha) != 0u ? 1.0 : clamp(color.a, 0.0, 1.0));
        WriteMotion(out_color);
        if ((surface.flags & kLinearOut) != 0u) {
            out_color.rgb = Decode(out_color.rgb); // so that the finish gives the class's own colour back
        }
        return;
    }
    if ((surface.flags & kFogFadesAlpha) != 0u) {
        color.a *= v_fog; // what it darkens is in the fog: so is the darkening
    } else if ((surface.flags & kFog) != 0u && (surface.flags & kFogInLight) != 0u) {
        color.rgb = FogInLight(color.rgb, surface.fog_color.rgb, v_fog);
    } else if ((surface.flags & kFog) != 0u) {
        color.rgb = mix(surface.fog_color.rgb, color.rgb, v_fog);
    }
    // As the GS's texture function saturates, which is what everything drawn here was made for: colours and alpha run to nearly 2, and past 1 they'd
    // change how a blend works, not just how bright it is. Onto linear light, what blends adds up past white, and the frame's finish eases it.
    out_color = clamp(color, 0.0, 1.0);
    if ((surface.flags & kUnclipped) != 0u) {
        out_color.rgb = max(color.rgb, 0.0);
    }
    if ((surface.flags & kSolidAlpha) != 0u) {
        out_color.a = 1.0;
    }
    WriteMotion(out_color); // how much it covers, judged as it's seen
    const vec3 own = vec3(surface.emissive_r, surface.emissive_g, surface.emissive_b);
    if ((surface.flags & kLinearOut) != 0u) {
        out_color.rgb = Decode(out_color.rgb) * (1.0 + own);
    } else if (any(greaterThan(own, vec3(0.0)))) {
        out_color.rgb = Encode(Decode(out_color.rgb) * (1.0 + own)); // onto the screen holding the encoding for the game's blends
    }
}
