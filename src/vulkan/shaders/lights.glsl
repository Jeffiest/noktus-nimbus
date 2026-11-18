// Point lights, clustered (PointLightHeader): the scene's view split into a grid of tiles across and slices in depth, each cell holding the lights that
// reach into it, so a pixel reads only its own cell's. Built for each frame by cluster.comp; read by the mesh shaders, which define POINT_LIGHTS_READ.

const uint kClusterTilesX = 16u;
const uint kClusterTilesY = 9u;
const uint kClusterSlices = 24u;
const uint kClusterCount = kClusterTilesX * kClusterTilesY * kClusterSlices;
const uint kClusterStride = 32u; // a cell's count, then up to 31 lights
const uint kMostPointLights = 256u;
const uint kMostContacts = 16u;

#ifdef POINT_LIGHTS_READ
layout(std430, set = 0, binding = 2) readonly buffer PointLights {
#else
layout(std430, set = 0, binding = 0) buffer PointLights {
#endif
    mat4  projection;         // the scene's eye to clip
    mat4  inverse_projection; // its clip to eye
    mat4  view;               // its world to eye, as this frame stands
    mat4  shadow[3];          // the sun's: eye to each cascade's clip (x and y -1 to 1, depth 0 to 1 along the light)
    vec4  shadow_far;         // where each cascade ends, in eye distance (clip w); w, where shadows end
    vec4  shadow_texel;       // each cascade's texel, in world units
    float near;               // where the first slice begins, in eye distance (clip w)
    float slice_scale;        // slices per unit of log(distance / near)
    uint  count;
    uint  shadows;            // 1 when the sun casts shadows this frame
    uint  contact_count;      // contact shadows
    uint  world_casts;        // 1 when the world's own surfaces cast into the sun's shadows
    uint  unused1;
    uint  unused2;
    vec4  up;                 // the world's up in the eye's space, for the contact shadows
    vec4  lights[kMostPointLights * 2]; // each: its eye position and range, then its colour and size squared
    uint  clusters[kClusterCount * kClusterStride];
    vec4  contacts[kMostContacts * 2]; // each: its eye position and radius, then its strength
} point_lights;

// The slice holding what's this far from the eye (clip w).
uint ClusterSlice(float distance_) {
    if (!(distance_ > point_lights.near)) {
        return 0u;
    }
    return min(uint(log(distance_ / point_lights.near) * point_lights.slice_scale), kClusterSlices - 1u);
}

// The cell holding a point at this clip position (x, y, w).
uint ClusterAt(vec3 clip) {
    const vec2  ndc = clip.z > 0.0 ? clip.xy / clip.z : vec2(0.0);
    const uvec2 tile = uvec2(clamp((ndc * 0.5 + 0.5) * vec2(kClusterTilesX, kClusterTilesY), vec2(0.0), vec2(kClusterTilesX - 1u, kClusterTilesY - 1u)));
    return (ClusterSlice(clip.z) * kClusterTilesY + tile.y) * kClusterTilesX + tile.x;
}
