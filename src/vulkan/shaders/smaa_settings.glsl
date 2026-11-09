// SMAA's settings for Noktus, shared by its three passes: the reference's ultra preset's values (third_party/smaa/SMAA.hlsl), for the most anti-aliasing, with the
// edge threshold raised over texture detail by depth (see smaa_edges.frag), for the least blur. SMAA_RT_METRICS is pushed: 1 / width, 1 / height, width,
// height.

layout(push_constant) uniform Smaa {
    vec4  metrics;
    float use_depth; // edges and T2x's resolve: 0 where the GPU can't read depth
    float subsample; // weights: T2x's jitter this frame (1 or 2), which picks the area table's part; 0 for SMAA 1x
    float restart;   // T2x's resolve: 1 when there's no frame before to blend with
} smaa_;

#define SMAA_RT_METRICS smaa_.metrics
#define SMAA_GLSL_4
#define SMAA_THRESHOLD 0.05
#define SMAA_MAX_SEARCH_STEPS 32
#define SMAA_MAX_SEARCH_STEPS_DIAG 16
#define SMAA_CORNER_ROUNDING 25
