// A mesh's constants (ObjectConstants), read by mesh.vert and, for light worked out per pixel, by the mesh fragment shader (draw2d.frag with MESH).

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
    vec4 hemisphere;   // the scene's light (SceneLight): up, none for ambient alike from every side, then the ground's share of the ambient
    vec4 linear_ambient;  // the ambient in linear light (LinearLight in draw2d.frag), worked out once per draw
    vec4 linear_light[4]; // each light's intensity in linear light, likewise
    vec4 detail;          // with kObjectDetail: the normal map's strength, then how many times it repeats over the uvs
} object;

const uint kObjectLit = 1u;
const uint kObjectVertexColors = 2u;
const uint kObjectFogged = 4u;
const uint kObjectTextured = 8u;
const uint kObjectScreenUv = 16u;
const uint kObjectWorldUv = 32u;
const uint kObjectVertexOcclusion = 32768u; // lit, its vertices' occlusion baked from its shape (a_occlusion) taking its ambient down
const uint kObjectDetailOcclusion = 16384u; // lit, with an occlusion map (binding 10) taking its ambient down
const uint kObjectDetail = 8192u;       // lit, with a normal map (binding 9) tilting its normal at each pixel
const uint kObjectWaterPattern = 4096u; // water with a pattern of its own (binding 8), at its uvs, which are no ripple
const uint kObjectContact = 2048u;    // the contact shadows darken it (lights.glsl)
const uint kObjectOccluded = 1024u;   // lit, of the camera the frame's ambient occlusion was made from: its eye distance is passed on (v_cluster.z)
const uint kObjectInScene = 64u;      // in the scene the point lights and the sun light (lights.glsl)
const uint kObjectPointLights = 128u; // and the point lights reach it
const uint kObjectClipped = 512u;     // drawn into water's reflection: what's below the water's plane isn't drawn; the plane, in the object's own space,
                                      // is previous_mvp's first column, which a draw into a surface, with no motion, doesn't use
const uint kObjectWater = 256u;       // unlit water drawn from what's behind it: normal_axes and world_u.yzw place it in the world in metres (mesh.vert),
                                      // world_u.x is the time in seconds, world_v the frame on the target (0 to 1: left, top, right, bottom)

// The most a colour can multiply by, as the game's light saturates at twice a texture's own brightness.
const float kBrightest = 255.0 / 128.0;
