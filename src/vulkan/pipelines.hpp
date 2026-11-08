#pragma once

#include <vulkan/vulkan.h>

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <span>
#include <cstdint>
#include <map>
#include <tuple>

#include "noktus/material.hpp"
#include "noktus/vulkan_renderer.hpp"

namespace noktus {

constexpr VkDeviceSize kObjectStride = 512;

// What 2D's shaders take: position in clip space, uv normalised.
struct GpuVertex {
    float x, y, z, u, v, r, g, b, a, fog;
};

struct GpuVertex3D {
    float px, py, pz, nx, ny, nz, u, v, r, g, b, a;
};

// Matches mesh.vert's Object.
struct ObjectConstants {
    float         mvp[16];
    float         normal_axes[3][4];
    float         light_direction[4][4];
    float         light_color[4][4];
    float         ambient[4];
    float         tint[4];
    float         ambient_tint[4];
    float         fog[4];
    float         world_u[4];
    float         world_v[4];
    float         pixel[2];
    std::uint32_t flags;
    std::uint32_t light_count;
};
static_assert(sizeof(ObjectConstants) <= kObjectStride);

constexpr std::uint32_t kObjectLit = 1;
constexpr std::uint32_t kObjectVertexColors = 2;
constexpr std::uint32_t kObjectFogged = 4;
constexpr std::uint32_t kObjectTextured = 8;
constexpr std::uint32_t kObjectScreenUv = 16;
constexpr std::uint32_t kObjectWorldUv = 32;

struct SurfaceConstants {
    float         fog_color[4];
    float         missing_alpha;
    float         alpha_reference;
    std::uint32_t flags;
    std::uint32_t alpha_test;
    float         class_color[4]; // with VulkanHost::class_view, the colour of the draw's class, alpha 1; otherwise all 0
};

// What the output pass is pushed, laid out as output.frag's block is. Patches are in the output's pixels: left, top, right, bottom.
struct OutputConstants {
    float step;
    float solid;
    float encoding;
    float paper_white;
    float peak;
    float patch_count;
    float patch_nits[2];
    float patch_rects[2][4];
};
static_assert(sizeof(OutputConstants) == 64);
static_assert(kMostHdrPatches == 2, "OutputConstants and output.frag hold two patches");

constexpr std::uint32_t kTextured = 1;
constexpr std::uint32_t kNoTextureAlpha = 2;
constexpr std::uint32_t kBlackIsClear = 4;
constexpr std::uint32_t kFog = 8;
constexpr std::uint32_t kSolidAlpha = 16;

/**
 * The pipelines and samplers materials need. Every material's pipeline is made when this starts, on threads of its own, so that drawing never waits for one;
 * the output pass's are made for each format as it's prepared. A pipeline cache kept in a file, when there is one, makes that quicker the next time.
 */
class Pipelines {
public:
    /** cache_file may be empty, for none. A file made by another GPU or driver is left unused and replaced. */
    Pipelines(VkDevice device, VkPhysicalDevice physical, std::filesystem::path cache_file);
    ~Pipelines();
    Pipelines(const Pipelines &) = delete;
    Pipelines &operator=(const Pipelines &) = delete;

    /**
     * Depth, culling and the stencil come from the material with each draw: see SetDrawState. In the interface's target (interface) alpha adds up as
     * coverage, so that the target can be laid over the scene; only the blends InterfaceHolds says can go there.
     */
    VkPipeline                    For(const Material &material, bool lines, bool mesh, bool interface = false);
    /** Whether a blend can be drawn into the interface's target and give, laid over the scene, what drawing onto the scene gives. */
    static bool                   InterfaceHolds(Blend blend);
    /** Lays the interface's target over the scene, leaving the scene's alpha. */
    VkPipeline                    Composite() const { return composite_; }
    /** Sets what a material says of depth, culling and the stencil, after binding its pipeline. */
    static void                   SetDrawState(VkCommandBuffer commands, const Material &material);
    /** Draws a finished picture over the whole of an image of this format. */
    VkPipeline                    Output(VkFormat format);
    /** Makes Output's pipeline for a format ahead of its use. */
    void                          PrepareOutput(VkFormat format);
    /** Pipelines that had to be made while drawing, since this started. There should be none. */
    std::uint64_t                 MadeLate() const { return made_late_.load(); }
    /** Samples above 1 filter at an angle, for a material that's filtered at all. */
    VkSampler                     SamplerFor(const Material &material, int anisotropy = 0);
    VkPipelineLayout              Layout() const { return pipeline_layout_; }
    PFN_vkCmdPushDescriptorSetKHR PushDescriptors() const { return push_descriptors_; }

private:
    using PipelineKey = std::tuple<Blend, bool, bool, bool, bool>; // blend, writes colour, lines, mesh, the interface's target
    static constexpr unsigned kMostMakers = 8;
    using SamplerKey = std::tuple<Filter, Wrap, Wrap, int>;

    VkShaderModule Module(const std::uint32_t *code, std::size_t bytes) const;
    VkPipeline     MakeMaterial(const PipelineKey &key) const;
    VkPipeline     MakeOutput(VkFormat format) const;
    VkPipeline     MakeComposite() const;
    void           MakeAhead();
    bool           Ours(std::span<const char> data) const;
    void           OpenCache(VkPhysicalDevice physical);
    void           SaveCache();

    VkDevice                          device_ = VK_NULL_HANDLE;
    std::filesystem::path             cache_file_;
    VkPipelineCache                   cache_ = VK_NULL_HANDLE;
    std::size_t                       saved_pipelines_ = 0; // how many there were when the cache was last written
    std::size_t                       loaded_bytes_ = 0;
    VkPhysicalDeviceProperties        properties_ = {};
    std::atomic<std::uint64_t>        made_late_ = 0;
    VkShaderModule                    vertex_module_ = VK_NULL_HANDLE;
    VkShaderModule                    mesh_module_ = VK_NULL_HANDLE;
    VkShaderModule                    fragment_module_ = VK_NULL_HANDLE;
    VkShaderModule                    output_vertex_module_ = VK_NULL_HANDLE;
    VkShaderModule                    output_fragment_module_ = VK_NULL_HANDLE;
    VkShaderModule                    interface_module_ = VK_NULL_HANDLE;
    VkPipeline                        composite_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout             set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout                  pipeline_layout_ = VK_NULL_HANDLE;
    PFN_vkCmdPushDescriptorSetKHR     push_descriptors_ = nullptr;
    std::map<PipelineKey, VkPipeline> pipelines_;
    std::map<VkFormat, VkPipeline>    output_pipelines_;
    std::map<SamplerKey, VkSampler>   samplers_;
};

} // namespace noktus
