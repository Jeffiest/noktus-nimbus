// SMAA's settings for Noktus, shared by its three passes: the reference's ultra preset's values (third_party/smaa/SMAA.hlsl), for the most anti-aliasing, with the
// edge threshold raised over texture detail by depth (see smaa_edges.frag), for the least blur. SMAA_RT_METRICS is pushed: 1 / width, 1 / height, width,
// height.

layout(push_constant) uniform Smaa {
    vec4  metrics;
    float use_depth; // edges only: 0 where the GPU can't read depth, so every edge is found by colour alone
} smaa_;

#define SMAA_RT_METRICS smaa_.metrics
#define SMAA_GLSL_4
#define SMAA_THRESHOLD 0.05
#define SMAA_MAX_SEARCH_STEPS 32
#define SMAA_MAX_SEARCH_STEPS_DIAG 16
#define SMAA_CORNER_ROUNDING 25
