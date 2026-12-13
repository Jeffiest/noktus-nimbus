#version 450
#extension GL_GOOGLE_include_directive : require

#ifdef PULLED
// Ground grass's thin blades (grass.comp): no vertex streams, each blade a record its five corners are built from, as Ghost of Tsushima draws its
// grass: five times less for the GPU to write and read than the corners themselves.
struct Blade {
    vec4 foot_width;  // its foot in the world; its width there
    uint side;        // across it, x and z, as halves
    uint color;       // its colour at its middle, halved, as unorm bytes
    uint tip_now;     // where its tip stands from its foot, now: x and y as halves
    uint tip_now_z;   // and z, and the frame before's x
    uint tip_before;  // the frame before's y and z
    uint mid_now;     // its middle, likewise
    uint mid_now_z;
    uint mid_before;
};
layout(std430, set = 0, binding = 11) readonly buffer Blades {
    Blade blades[];
};
vec3  a_position;
vec3  a_normal;
vec2  a_uv;
vec4  a_color;
float a_occlusion;
#ifdef MOTION
vec3 a_previous_position;
#endif

// A corner of its blade (0 and 1 the foot, 2 and 3 the middle, 4 the tip), and where the frame before drew it.
void Pull() {
    const uint  index = uint(gl_VertexIndex);
    const Blade blade = blades[index / 5u];
    const uint  corner = index % 5u;
    const vec3  foot = blade.foot_width.xyz;
    const vec2  across = unpackHalf2x16(blade.side);
    const vec3  side = vec3(across.x, 0.0, across.y) * (0.5 * blade.foot_width.w);
    const vec2  tip_xy = unpackHalf2x16(blade.tip_now);
    const vec2  tip_z = unpackHalf2x16(blade.tip_now_z);
    const vec2  tip_before_yz = unpackHalf2x16(blade.tip_before);
    const vec2  mid_xy = unpackHalf2x16(blade.mid_now);
    const vec2  mid_z = unpackHalf2x16(blade.mid_now_z);
    const vec2  mid_before_yz = unpackHalf2x16(blade.mid_before);
    const vec3  tip = foot + vec3(tip_xy, tip_z.x);
    const vec3  tip_before = foot + vec3(tip_z.y, tip_before_yz);
    const vec3  mid = foot + vec3(mid_xy, mid_z.x);
    const vec3  mid_before = foot + vec3(mid_z.y, mid_before_yz);
    const float sign = (corner & 1u) == 0u ? -1.0 : 1.0;
    vec3        before;
    if (corner < 2u) {
        a_position = foot + side * sign;
        before = a_position;
    } else if (corner < 4u) {
        a_position = mid + side * (0.64 * sign);
        before = mid_before + side * (0.64 * sign);
    } else {
        a_position = tip;
        before = tip_before;
    }
    // Mostly up, as the ground under it is lit, turned a little the way the blade faces (square to its side).
    a_normal = normalize(vec3(0.0, 1.0, 0.0) + 0.4 * vec3(across.y, 0.0, -across.x));
    a_uv = vec2(0.5);
    // Dark at its foot, its colour at its middle, lighter and yellower at its tip.
    const vec3 middle = unpackUnorm4x8(blade.color).rgb * 2.0;
    a_color = vec4(corner < 2u ? middle * 0.74 : corner < 4u ? middle : middle * vec3(1.28, 1.26, 1.05), 1.0);
    a_occlusion = corner < 2u ? 0.7 : corner < 4u ? 0.9 : 1.0;
#ifdef MOTION
    a_previous_position = before;
#endif
}
#else
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec2 a_uv;
layout(location = 3) in vec4 a_color;
layout(location = 5) in float a_occlusion; // baked from its surroundings, 1 open
#ifdef MOTION
layout(location = 4) in vec3 a_previous_position; // where this frame's frame before drew the vertex, in the object
#endif
#endif

#include "object.glsl"
#include "sway.glsl"
#define POINT_LIGHTS_READ
#include "lights.glsl"

#ifdef MOTION
// TAA's jitter for this draw, in clip space per w: none for what isn't in the world. After the fragment shader's constants.
layout(push_constant) uniform Jitter {
    layout(offset = 80) vec2 offset;
} jitter_;
#endif

// The same place from every pipeline drawing it: foliage's colour is tested EQUAL against the depth its pre-pass laid down.
invariant gl_Position;

layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_color;
layout(location = 2) noperspective out float v_fog;
layout(location = 5) out vec3 v_normal; // lit, the normal in the light's space, unnormalised
layout(location = 6) out vec3 v_eye;     // in the point lights' scene, where it is in the eye's space
layout(location = 7) out vec3 v_cluster; // and its clip x, y and w, unsnapped, for the cell it's in
layout(location = 8) out float v_clip;   // drawn into water's reflection: how far above the water's plane, below which it isn't drawn
layout(location = 9) out vec2 v_ripple;  // water (kObjectWater): its ripple's shift alone, for the fragment shader to add to where on the screen it is
layout(location = 10) out vec3 v_place; // with kObjectDetail: where it is in the light's space, for the normal map's tangents
layout(location = 11) out float v_occlusion; // with kObjectVertexOcclusion: how much of the sky its surroundings leave it, 1 without
#ifdef MOTION
layout(location = 3) out vec4 v_current;  // clip, unsnapped and unjittered
layout(location = 4) out vec4 v_previous; // the frame before's clip
#endif

void main() {
#ifdef PULLED
    Pull();
#endif
    const bool swayed = (object.flags & kObjectSway) != 0u;
    const bool leaves = (object.flags & kObjectSwayLeaves) != 0u;
    const bool strands = (object.flags & kObjectSwayStrands) != 0u; // its picture's cells where the others' base is (sway_now.w)
    const vec3 placed = !swayed  ? a_position
                        : strands ? StrandSwayed(a_position, a_normal, a_uv, a_color.r, object.sway_now.w, object.sway_more.z, object.sway_more.x)
                                  : Swayed(a_position, a_uv, a_color.r, leaves, object.sway_now.w, object.sway_before.w, object.sway_now.xyz, object.sway_more.z,
                                           object.sway_more.x);
    vec4 position = vec4(placed, 1.0);
    vec4 clip = object.mvp * position;
    v_clip = (object.flags & kObjectClipped) != 0u ? dot(object.previous_mvp[0], position) : 1.0;
#ifdef MOTION
    v_current = clip;
    // Where the frame before drew it: swayed as it was then.
    const vec3 placed_before = !swayed  ? a_previous_position
                               : strands ? StrandSwayed(a_previous_position, a_normal, a_uv, a_color.r, object.sway_now.w, object.sway_more.w, object.sway_more.y)
                                         : Swayed(a_previous_position, a_uv, a_color.r, leaves, object.sway_now.w, object.sway_before.w, object.sway_before.xyz,
                                                  object.sway_more.w, object.sway_more.y);
    v_previous = object.previous_mvp * vec4(placed_before, 1.0);
#endif
    // Lit by the point lights, its place in the eye's space comes from where it lands, through the projection it was drawn with: that already holds
    // whatever flattened it onto a plane.
    v_eye = vec3(0.0);
    v_cluster = vec3(0.0);
    if ((object.flags & kObjectInScene) != 0u) {
        const vec4 eye = point_lights.inverse_projection * clip;
        v_eye = eye.xyz / eye.w;
        v_cluster = clip.xyw;
    } else if ((object.flags & kObjectPathDepth) != 0u) {
        const vec4 eye = point_lights.inverse_projection * clip;
        v_eye = eye.xyz / eye.w;
    } else if ((object.flags & kObjectOccluded) != 0u) {
        v_cluster = clip.xyw; // its eye distance alone, for ambient occlusion, in a frame without lights
    }
    // Lifted (MeshDraw::lift), in the scene's own view: its depth as if it stood that much nearer along its line of sight, where it lands on the
    // screen kept; after its place in the eye's space above, so its light is where it stands. Less of it close to the eye, none within twice
    // the lift, so nothing near is lifted past the near plane.
    if (object.surface.z > 0.0 && (object.flags & kObjectInScene) != 0u && (object.flags & kObjectClipped) == 0u && clip.w > 0.0) {
        const vec4  eye = point_lights.inverse_projection * clip;
        const vec3  at = eye.xyz / eye.w;
        const float distance = length(at);
        const float lift = object.surface.z * smoothstep(2.0 * object.surface.z, 6.0 * object.surface.z, distance);
        const vec4  nearer = point_lights.projection * vec4(at * ((distance - lift) / distance), 1.0);
        clip.z = nearer.z / nearer.w * clip.w;
    }
    // Ground cells reach the same screen edge through different transforms: snapping closes the seams between them.
    if (clip.w != 0.0) {
        vec2 ndc = clip.xy / clip.w;
        clip.xy = round(ndc / object.pixel) * object.pixel * clip.w;
    }
#ifdef MOTION
    // The very last thing, so motion and the snap above stay unjittered.
    clip.xy += jitter_.offset * clip.w;
#endif
    gl_Position = clip;

    // Lit, the light is worked out for each pixel (the mesh fragment shader): what's passed on is what it multiplies, the vertex's colour and the
    // surface's opacity, and the normal it's turned to. Unlit, the colour is the surface's, as the game drew it.
    vec3  color = object.tint.rgb;
    float alpha = object.tint.a;
    const bool lit = (object.flags & kObjectLit) != 0u;
    if (lit) {
        mat3 axes = mat3(object.normal_axes[0].xyz, object.normal_axes[1].xyz, object.normal_axes[2].xyz);
        v_normal = axes * a_normal;
        color = vec3(1.0);
        v_place = (object.flags & kObjectDetail) != 0u ? axes * placed : vec3(0.0);
        v_occlusion = (object.flags & kObjectVertexOcclusion) != 0u ? a_occlusion : 1.0;
    } else {
        v_place = vec3(0.0);
        v_occlusion = 1.0;
        // Water's waves are laid where it is in the world, in metres, so they stay put as the camera moves, or as the water's object is moved
        // (the dungeons' moves to the nearest pool): draw2d.frag with REFRACT.
        const mat3 world = mat3(object.normal_axes[0].xyz, object.normal_axes[1].xyz, object.normal_axes[2].xyz);
        v_normal = (object.flags & kObjectWater) != 0u ? world * placed + object.world_u.yzw : vec3(0.0);
    }
    if ((object.flags & kObjectVertexColors) != 0u) {
        color *= a_color.rgb;
        alpha *= a_color.a;
    }
    alpha = clamp(alpha, 0.0, kBrightest);
    if (lit) {
        v_color = vec4(color, alpha);
    } else {
        color = clamp(color, 0.0, kBrightest);
        // Without a texture there's nothing to multiply: the colour is the surface.
        v_color = (object.flags & kObjectTextured) != 0u ? vec4(color, alpha) : vec4(color / kBrightest, alpha);
    }

    v_uv = (object.flags & kObjectWorldUv) != 0u ? vec2(dot(object.world_u, position), dot(object.world_v, position))
         : (object.flags & kObjectScreenUv) != 0u ? clip.xy / clip.w * 0.5 + 0.5 + a_uv
                                            : a_uv;
    // A place on the screen is not a thing to interpolate with perspective across a triangle: water takes its own from where it's drawn, and its
    // ripple's shift from here. A ground's band whose line wanders takes where it is in the world instead, for the noise there.
    v_ripple = (object.flags & kObjectEdgeNoise) != 0u ? vec2(dot(object.world_u, position), dot(object.world_v, position))
             : (object.flags & (kObjectWater | kObjectWaterPattern)) == kObjectWater ? a_uv
                                                                                       : vec2(0.0);
    v_fog = 1.0;
    if ((object.flags & kObjectFogged) != 0u) {
        float strength = clip.w <= 0.0 ? 0.0 : object.fog.x + object.fog.y / clip.w;
        v_fog = clamp(strength, object.fog.z, object.fog.w) / 255.0;
    }
}
