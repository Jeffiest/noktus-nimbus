#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec2 a_uv;
layout(location = 3) in vec4 a_color;
layout(location = 5) in float a_occlusion; // baked from its surroundings, 1 open
#ifdef MOTION
layout(location = 4) in vec3 a_previous_position; // where this frame's frame before drew the vertex, in the object
#endif

#include "object.glsl"
#define POINT_LIGHTS_READ
#include "lights.glsl"

#ifdef MOTION
// TAA's jitter for this draw, in clip space per w: none for what isn't in the world. After the fragment shader's constants.
layout(push_constant) uniform Jitter {
    layout(offset = 80) vec2 offset;
} jitter_;
#endif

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
    vec4 position = vec4(a_position, 1.0);
    vec4 clip = object.mvp * position;
    v_clip = (object.flags & kObjectClipped) != 0u ? dot(object.previous_mvp[0], position) : 1.0;
#ifdef MOTION
    v_current = clip;
    v_previous = object.previous_mvp * vec4(a_previous_position, 1.0);
#endif
    // Lit by the point lights, its place in the eye's space comes from where it lands, through the projection it was drawn with: that already holds
    // whatever flattened it onto a plane.
    v_eye = vec3(0.0);
    v_cluster = vec3(0.0);
    if ((object.flags & kObjectInScene) != 0u) {
        const vec4 eye = point_lights.inverse_projection * clip;
        v_eye = eye.xyz / eye.w;
        v_cluster = clip.xyw;
    } else if ((object.flags & kObjectOccluded) != 0u) {
        v_cluster = clip.xyw; // its eye distance alone, for ambient occlusion, in a frame without lights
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
        v_place = (object.flags & kObjectDetail) != 0u ? axes * a_position : vec3(0.0);
        v_occlusion = (object.flags & kObjectVertexOcclusion) != 0u ? a_occlusion : 1.0;
    } else {
        v_place = vec3(0.0);
        v_occlusion = 1.0;
        // Water's waves are laid where it is in the world, in metres, so they stay put as the camera moves, or as the water's object is moved
        // (the dungeons' moves to the nearest pool): draw2d.frag with REFRACT.
        const mat3 world = mat3(object.normal_axes[0].xyz, object.normal_axes[1].xyz, object.normal_axes[2].xyz);
        v_normal = (object.flags & kObjectWater) != 0u ? world * a_position + object.world_u.yzw : vec3(0.0);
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
    // ripple's shift from here.
    v_ripple = (object.flags & (kObjectWater | kObjectWaterPattern)) == kObjectWater ? a_uv : vec2(0.0);
    v_fog = 1.0;
    if ((object.flags & kObjectFogged) != 0u) {
        float strength = clip.w <= 0.0 ? 0.0 : object.fog.x + object.fog.y / clip.w;
        v_fog = clamp(strength, object.fog.z, object.fog.w) / 255.0;
    }
}
