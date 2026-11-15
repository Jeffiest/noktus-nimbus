#version 450
#extension GL_GOOGLE_include_directive : require

#include "colour.glsl"
#ifdef MESH
#include "object.glsl"
#define POINT_LIGHTS_READ
#include "lights.glsl"
layout(set = 0, binding = 3) uniform sampler2DArrayShadow shadow_map; // the sun's cascades
#endif
#ifdef REFRACT
layout(set = 0, binding = 4) uniform sampler2D scene_depth; // the scene's, attached read-only meanwhile

// How far from the eye what's at this place on the screen and depth is, in the scene's camera (the point lights' header holds its inverse projection).
float EyeDistanceAt(vec2 at, float depth) {
    const vec4 eye = point_lights.inverse_projection * vec4(at * 2.0 - 1.0, depth, 1.0);
    return eye.w > 1e-6 ? length(eye.xyz / eye.w) : 1e6;
}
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
} surface;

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
vec3 Normal() {
    const float length_ = length(v_normal);
    return length_ > 1e-6 ? v_normal / length_ : vec3(0.0);
}

// The game's light on a lit mesh, for this pixel: the ambient, and each light by how squarely the surface faces it, in the game's units (1 is the art's
// own brightness), summed in the display's encoding as the game summed it.
vec3 Light() {
    const vec3 normal = Normal();
    vec3       light = vec3(0.0);
    for (uint i = 0u; i < min(object.light_count & 0xFFu, 4u); i++) {
        light += max(dot(normal, -object.light_direction[i].xyz), 0.0) * object.light_color[i].rgb;
    }
    return object.ambient.rgb * object.ambient_tint.rgb + light * object.tint.rgb;
}

// How much of the ambient falls on a surface facing this way (SceneLight): more from the sky above than the ground below, a surface facing sideways
// getting the ambient itself. Alike from every side where the scene has no up.
float Hemisphere(vec3 normal) {
    const vec3  up = object.hemisphere.xyz;
    const float ground = object.hemisphere.w;
    if (dot(up, up) < 0.5) {
        return 1.0;
    }
    const float facing_up = dot(normal, up) * 0.5 + 0.5; // 1 facing up, 0 down, a half sideways (and where the normal is nothing)
    return mix(ground, 1.0, facing_up) * 2.0 / (1.0 + ground);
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

// How much of the sun's light reaches this pixel, 0 to 1: its cascade's shadow map compared across nine places a texel apart, each filtered between
// its four nearest texels, so a shadow's edge is soft. The pixel is moved a texel or so off its surface first, so a surface doesn't shadow itself.
// Past the shadow distance, and outside the scene, all of it; shadows fade out over the last tenth.
float SunReaches(vec3 facing) {
    if ((object.flags & kObjectInScene) == 0u || point_lights.shadows == 0u) {
        return 1.0;
    }
    const float distance_ = v_cluster.z;
    if (!(distance_ < point_lights.shadow_far.w)) {
        return 1.0;
    }
    const int   cascade = distance_ <= point_lights.shadow_far.x ? 0 : distance_ <= point_lights.shadow_far.y ? 1 : 2;
    const float texel_world = point_lights.shadow_texel[cascade];
    const vec4  at = point_lights.shadow[cascade] * vec4(v_eye + facing * (texel_world * 1.5), 1.0);
    const vec2  uv = at.xy * 0.5 + 0.5;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))) || at.z > 1.0) {
        return 1.0;
    }
    const float step_ = 1.0 / float(textureSize(shadow_map, 0).x);
    float       reached = 0.0;
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            reached += texture(shadow_map, vec4(uv + vec2(x, y) * step_, float(cascade), at.z));
        }
    }
    reached /= 9.0;
    const float fade = smoothstep(point_lights.shadow_far.w * 0.9, point_lights.shadow_far.w, distance_);
    return mix(reached, 1.0, fade);
}

// The light falling on this pixel in linear light, as modern games light (the owner's direction of 2026-11-13): the ambient, and each light an intensity
// falling off with the cosine of the angle it strikes at, all added as light adds. Each of the game's lights becomes the intensity that makes a surface
// facing it squarely, the ambient with it, as bright as the game made it (its own sum, decoded), and the ambient the game's, decoded, coming more from
// above than below (Hemisphere).
vec3 LinearLight() {
    // The ambient and each light's intensity come worked out for the draw (ObjectConstants), the same for all its pixels.
    const vec3 normal = Normal();
    vec3       light = object.linear_ambient.rgb * Hemisphere(normal);
    // Each light the sun's (marked shadowed) reaches the pixel only as much as the sun's shadow map lets it.
    const uint shadowed = object.light_count >> 8;
    const bool any_shadowed = shadowed != 0u && (object.flags & kObjectInScene) != 0u;
    const float sun = any_shadowed ? SunReaches(mat3(point_lights.view) * normal) : 1.0;
    for (uint i = 0u; i < min(object.light_count & 0xFFu, 4u); i++) {
        const float reaches = ((shadowed >> i) & 1u) != 0u ? sun : 1.0;
        light += max(dot(normal, -object.light_direction[i].xyz), 0.0) * object.linear_light[i].rgb * reaches;
    }
    return light + PointLight(normal);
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
        vec4 texel = texture(albedo, uv);
        if ((surface.flags & kTexelLinear) != 0u) {
            texel.rgb = Encode(texel.rgb);
        }
        if ((surface.flags & kNoTextureAlpha) != 0u) {
            bool black = texel.r + texel.g + texel.b == 0.0;
            texel.a = (surface.flags & kBlackIsClear) != 0u && black ? 0.0 : surface.missing_alpha;
        }
        color *= texel;
#ifdef REFRACT
        // Seen through more water, what's behind is tinted by the water's colour more: light passing through it is taken by it, channel by channel, as it
        // goes (Beer-Lambert), the game's tint being what one clarity's depth of it takes. At the shallow edge it's as the game drew it; held to eight
        // clarities, so water over a pit with no floor seen stays its deepest colour rather than black.
        if (surface.water_clarity > 0.0 && (object.flags & kObjectInScene) != 0u) {
            const vec2  here = gl_FragCoord.xy / vec2(textureSize(scene_depth, 0));
            const float through = clamp(EyeDistanceAt(here, texture(scene_depth, here).r) - EyeDistanceAt(here, gl_FragCoord.z), 0.0, 8.0 * surface.water_clarity);
            color.rgb *= pow(clamp(v_color.rgb, vec3(1e-3), vec3(1.0)), vec3(through / surface.water_clarity));
        }
#endif
    }
#ifdef MESH
    // The art's colour (texel and vertex colour) in linear light, lit there, and encoded again, so the fog, light of its own and the screen's kind follow
    // as for everything else.
    if (linear_light) {
        color.rgb = Encode(Decode(max(color.rgb, 0.0)) * LinearLight());
    }
#endif
    if (!Passes(color.a)) {
        discard;
    }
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
