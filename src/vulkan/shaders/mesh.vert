#version 450

layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec2 a_uv;
layout(location = 3) in vec4 a_color;
#ifdef MOTION
layout(location = 4) in vec3 a_previous_position; // where this frame's frame before drew the vertex, in the object
#endif

layout(set = 0, binding = 1) uniform Object {
    mat4 mvp;
    vec4 normal_axes[3];
    vec4 light_direction[4];
    vec4 light_color[4];
    vec4 ambient;
    vec4 tint; // alpha is opacity
    vec4 ambient_tint;
    vec4 fog; // offset, scale, minimum, maximum
    vec4 world_u;
    vec4 world_v;
    vec2 pixel; // a sixteenth of the frame's pixel, in clip space
    uint flags;
    uint light_count;
    mat4 previous_mvp; // the frame before's: object to clip
} object;

const uint kLit = 1u;
const uint kVertexColors = 2u;
const uint kFogged = 4u;
const uint kTextured = 8u;
const uint kScreenUv = 16u;
const uint kWorldUv = 32u;

// The most a colour can multiply by, as light saturates at twice a texture's own brightness.
const float kBrightest = 255.0 / 128.0;

#ifdef MOTION
// TAA's jitter for this draw, in clip space per w: none for what isn't in the world. After the fragment shader's constants.
layout(push_constant) uniform Jitter {
    layout(offset = 80) vec2 offset;
} jitter_;
#endif

layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_color;
layout(location = 2) noperspective out float v_fog;
#ifdef MOTION
layout(location = 3) out vec4 v_current;  // clip, unsnapped and unjittered
layout(location = 4) out vec4 v_previous; // the frame before's clip
#endif

void main() {
    vec4 position = vec4(a_position, 1.0);
    vec4 clip = object.mvp * position;
#ifdef MOTION
    v_current = clip;
    v_previous = object.previous_mvp * vec4(a_previous_position, 1.0);
#endif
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

    vec3 color = object.tint.rgb;
    float alpha = object.tint.a;
    if ((object.flags & kLit) != 0u) {
        mat3 axes = mat3(object.normal_axes[0].xyz, object.normal_axes[1].xyz, object.normal_axes[2].xyz);
        vec3 normal = normalize(axes * a_normal);
        vec3 light = vec3(0.0);
        for (uint i = 0u; i < min(object.light_count, 4u); i++) {
            light += max(dot(normal, -object.light_direction[i].xyz), 0.0) * object.light_color[i].rgb;
        }
        color = object.ambient.rgb * object.ambient_tint.rgb + light * object.tint.rgb;
    }
    if ((object.flags & kVertexColors) != 0u) {
        color *= a_color.rgb;
        alpha *= a_color.a;
    }
    color = clamp(color, 0.0, kBrightest);
    alpha = clamp(alpha, 0.0, kBrightest);
    // Without a texture there's nothing to multiply: the colour is the surface.
    v_color = (object.flags & kTextured) != 0u ? vec4(color, alpha) : vec4(color / kBrightest, alpha);

    v_uv = (object.flags & kWorldUv) != 0u ? vec2(dot(object.world_u, position), dot(object.world_v, position))
         : (object.flags & kScreenUv) != 0u ? clip.xy / clip.w * 0.5 + 0.5 + a_uv
                                            : a_uv;
    v_fog = 1.0;
    if ((object.flags & kFogged) != 0u) {
        float strength = clip.w <= 0.0 ? 0.0 : object.fog.x + object.fog.y / clip.w;
        v_fog = clamp(strength, object.fog.z, object.fog.w) / 255.0;
    }
}
