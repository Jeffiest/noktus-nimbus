#include "vulkan/pipelines.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <exception>
#include <fstream>
#include <iterator>
#include <mutex>
#include <span>
#include <thread>
#include <utility>
#include <vector>

#include "draw2d_frag.h"
#include "draw2d_vert.h"
#include "mesh_vert.h"
#include "output_frag.h"
#include "output_vert.h"
#include "interface_frag.h"
#include "vulkan/gpu.hpp"

namespace noktus {

Pipelines::Pipelines(VkDevice device, VkPhysicalDevice physical, std::filesystem::path cache_file) : device_(device), cache_file_(std::move(cache_file)) {
    OpenCache(physical);
    vertex_module_ = Module(k_draw2d_vert, sizeof(k_draw2d_vert));
    mesh_module_ = Module(k_mesh_vert, sizeof(k_mesh_vert));
    fragment_module_ = Module(k_draw2d_frag, sizeof(k_draw2d_frag));
    output_vertex_module_ = Module(k_output_vert, sizeof(k_output_vert));
    output_fragment_module_ = Module(k_output_frag, sizeof(k_output_frag));
    interface_module_ = Module(k_interface_frag, sizeof(k_interface_frag));

    std::array<VkDescriptorSetLayoutBinding, 2> bindings = {};
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    VkDescriptorSetLayoutCreateInfo layout = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layout.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    layout.bindingCount = static_cast<std::uint32_t>(bindings.size());
    layout.pBindings = bindings.data();
    Check(vkCreateDescriptorSetLayout(device_, &layout, nullptr, &set_layout_), "vkCreateDescriptorSetLayout");
    VkPushConstantRange push = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, static_cast<std::uint32_t>(std::max(sizeof(SurfaceConstants), sizeof(OutputConstants)))};
    VkPipelineLayoutCreateInfo pipeline = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pipeline.setLayoutCount = 1;
    pipeline.pSetLayouts = &set_layout_;
    pipeline.pushConstantRangeCount = 1;
    pipeline.pPushConstantRanges = &push;
    Check(vkCreatePipelineLayout(device_, &pipeline, nullptr, &pipeline_layout_), "vkCreatePipelineLayout");
    push_descriptors_ = reinterpret_cast<PFN_vkCmdPushDescriptorSetKHR>(vkGetDeviceProcAddr(device_, "vkCmdPushDescriptorSetKHR"));
    MakeAhead();
    composite_ = MakeComposite();
    SaveCache();
}

Pipelines::~Pipelines() {
    SaveCache();
    for (auto &[key, pipeline] : pipelines_) {
        vkDestroyPipeline(device_, pipeline, nullptr);
    }
    for (auto &[format, pipeline] : output_pipelines_) {
        vkDestroyPipeline(device_, pipeline, nullptr);
    }
    vkDestroyPipeline(device_, composite_, nullptr);
    for (auto &[key, sampler] : samplers_) {
        vkDestroySampler(device_, sampler, nullptr);
    }
    vkDestroyPipelineCache(device_, cache_, nullptr);
    vkDestroyPipelineLayout(device_, pipeline_layout_, nullptr);
    vkDestroyDescriptorSetLayout(device_, set_layout_, nullptr);
    vkDestroyShaderModule(device_, vertex_module_, nullptr);
    vkDestroyShaderModule(device_, mesh_module_, nullptr);
    vkDestroyShaderModule(device_, fragment_module_, nullptr);
    vkDestroyShaderModule(device_, output_vertex_module_, nullptr);
    vkDestroyShaderModule(device_, output_fragment_module_, nullptr);
    vkDestroyShaderModule(device_, interface_module_, nullptr);
}

VkShaderModule Pipelines::Module(const std::uint32_t *code, std::size_t bytes) const {
    VkShaderModuleCreateInfo info = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = bytes;
    info.pCode = code;
    VkShaderModule module = VK_NULL_HANDLE;
    Check(vkCreateShaderModule(device_, &info, nullptr, &module), "vkCreateShaderModule");
    return module;
}

VkSampler Pipelines::SamplerFor(const Material &material, int anisotropy) {
    const int  samples = material.filter == Filter::Linear && anisotropy > 1 ? anisotropy : 0;
    const auto key = std::make_tuple(material.filter, material.wrap_u, material.wrap_v, samples);
    const auto found = samplers_.find(key);
    if (found != samplers_.end()) {
        return found->second;
    }
    const VkFilter filter = material.filter == Filter::Nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
    const auto     address = [](Wrap wrap) { return wrap == Wrap::Repeat ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; };
    VkSamplerCreateInfo info = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    info.magFilter = filter;
    info.minFilter = filter;
    info.mipmapMode = material.filter == Filter::Nearest ? VK_SAMPLER_MIPMAP_MODE_NEAREST : VK_SAMPLER_MIPMAP_MODE_LINEAR;
    info.addressModeU = address(material.wrap_u);
    info.addressModeV = address(material.wrap_v);
    info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    info.maxLod = VK_LOD_CLAMP_NONE;
    info.anisotropyEnable = samples != 0 ? VK_TRUE : VK_FALSE;
    info.maxAnisotropy = static_cast<float>(std::max(samples, 1));
    VkSampler sampler = VK_NULL_HANDLE;
    Check(vkCreateSampler(device_, &info, nullptr, &sampler), "vkCreateSampler");
    samplers_[key] = sampler;
    return sampler;
}

// A cache is only used if it says it was made by this GPU and driver: some drivers trust what they're given.
bool Pipelines::Ours(std::span<const char> data) const {
    VkPipelineCacheHeaderVersionOne header = {};
    if (data.size() < sizeof(header)) {
        return false;
    }
    std::memcpy(&header, data.data(), sizeof(header));
    return header.headerSize >= sizeof(header) && header.headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE && header.vendorID == properties_.vendorID &&
           header.deviceID == properties_.deviceID && std::memcmp(header.pipelineCacheUUID, properties_.pipelineCacheUUID, VK_UUID_SIZE) == 0;
}

void Pipelines::OpenCache(VkPhysicalDevice physical) {
    vkGetPhysicalDeviceProperties(physical, &properties_);
    std::vector<char> data;
    if (!cache_file_.empty()) {
        std::ifstream file(cache_file_, std::ios::binary);
        data.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    }
    const bool ours = Ours(data);
    VkPipelineCacheCreateInfo info = {VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    loaded_bytes_ = ours ? data.size() : 0;
    info.initialDataSize = ours ? data.size() : 0;
    info.pInitialData = ours ? data.data() : nullptr;
    Check(vkCreatePipelineCache(device_, &info, nullptr, &cache_), "vkCreatePipelineCache");
}

// Written beside and then moved over, so that stopping halfway can't leave half a cache. A cache that can't be written costs only time.
void Pipelines::SaveCache() {
    const std::size_t count = pipelines_.size() + output_pipelines_.size();
    if (cache_file_.empty() || count == saved_pipelines_) {
        return;
    }
    std::size_t size = 0;
    if (vkGetPipelineCacheData(device_, cache_, &size, nullptr) != VK_SUCCESS || size == 0) {
        return;
    }
    if (size == loaded_bytes_) { // nothing new: every pipeline came from the file
        saved_pipelines_ = count;
        return;
    }
    std::vector<char> data(size);
    // A driver with nothing worth keeping can give data that wouldn't be taken back, and isn't worth writing.
    if (vkGetPipelineCacheData(device_, cache_, &size, data.data()) != VK_SUCCESS || !Ours(std::span(data).first(size))) {
        saved_pipelines_ = count;
        return;
    }
    std::error_code       error;
    std::filesystem::path part = cache_file_;
    part += ".part";
    {
        std::ofstream file(part, std::ios::binary | std::ios::trunc);
        file.write(data.data(), static_cast<std::streamsize>(size));
        if (!file) {
            std::filesystem::remove(part, error);
            return;
        }
    }
    std::filesystem::rename(part, cache_file_, error);
    if (error) {
        std::filesystem::remove(part, error);
        return;
    }
    saved_pipelines_ = count;
}

VkPipeline Pipelines::Output(VkFormat format) {
    const auto found = output_pipelines_.find(format);
    if (found != output_pipelines_.end()) {
        return found->second;
    }
    made_late_.fetch_add(1);
    return output_pipelines_[format] = MakeOutput(format);
}

void Pipelines::PrepareOutput(VkFormat format) {
    if (!output_pipelines_.contains(format)) {
        output_pipelines_[format] = MakeOutput(format);
    }
}

VkPipeline Pipelines::MakeOutput(VkFormat format) const {
    std::array<VkPipelineShaderStageCreateInfo, 2> stages = {};
    stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = output_vertex_module_;
    stages[0].pName = "main";
    stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = output_fragment_module_;
    stages[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo input = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo assembly = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo multisample = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState blend = {};
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo color_blend = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    color_blend.attachmentCount = 1;
    color_blend.pAttachments = &blend;
    const std::array<VkDynamicState, 2> dynamics = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = static_cast<std::uint32_t>(dynamics.size());
    dynamic.pDynamicStates = dynamics.data();
    VkPipelineRenderingCreateInfo rendering = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &format;
    VkGraphicsPipelineCreateInfo info = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    info.pNext = &rendering;
    info.stageCount = static_cast<std::uint32_t>(stages.size());
    info.pStages = stages.data();
    info.pVertexInputState = &input;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &multisample;
    info.pColorBlendState = &color_blend;
    info.pDynamicState = &dynamic;
    info.layout = pipeline_layout_;
    VkPipeline pipeline = VK_NULL_HANDLE;
    Check(vkCreateGraphicsPipelines(device_, cache_, 1, &info, nullptr, &pipeline), "vkCreateGraphicsPipelines");
    return pipeline;
}

VkPipeline Pipelines::MakeComposite() const {
    std::array<VkPipelineShaderStageCreateInfo, 2> stages = {};
    stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = output_vertex_module_;
    stages[0].pName = "main";
    stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = interface_module_;
    stages[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo input = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo assembly = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo multisample = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState blend = {};
    // Over, with the interface's colour already weighted by its alpha. The scene's alpha stays as the scene left it.
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    blend.blendEnable = VK_TRUE;
    blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.colorBlendOp = VK_BLEND_OP_ADD;
    VkPipelineColorBlendStateCreateInfo color_blend = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    color_blend.attachmentCount = 1;
    color_blend.pAttachments = &blend;
    const std::array<VkDynamicState, 2> dynamics = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = static_cast<std::uint32_t>(dynamics.size());
    dynamic.pDynamicStates = dynamics.data();
    VkPipelineRenderingCreateInfo rendering = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &kSceneFormat;
    rendering.depthAttachmentFormat = kDepthFormat; // laid on while the scene is being drawn, its depth attached and left alone
    rendering.stencilAttachmentFormat = kDepthFormat;
    VkPipelineDepthStencilStateCreateInfo depth = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkGraphicsPipelineCreateInfo info = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    info.pNext = &rendering;
    info.stageCount = static_cast<std::uint32_t>(stages.size());
    info.pStages = stages.data();
    info.pVertexInputState = &input;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &multisample;
    info.pColorBlendState = &color_blend;
    info.pDepthStencilState = &depth;
    info.pDynamicState = &dynamic;
    info.layout = pipeline_layout_;
    VkPipeline pipeline = VK_NULL_HANDLE;
    Check(vkCreateGraphicsPipelines(device_, cache_, 1, &info, nullptr, &pipeline), "vkCreateGraphicsPipelines");
    return pipeline;
}

bool Pipelines::InterfaceHolds(Blend blend) {
    return blend == Blend::Opaque || blend == Blend::Alpha || blend == Blend::Additive || blend == Blend::AddFixed;
}

VkPipeline Pipelines::For(const Material &material, bool lines, bool mesh, bool interface) {
    const PipelineKey key = {material.blend, material.writes_color, lines, mesh, interface};
    const auto        found = pipelines_.find(key);
    if (found != pipelines_.end()) {
        return found->second;
    }
    made_late_.fetch_add(1);
    return pipelines_[key] = MakeMaterial(key);
}

void Pipelines::SetDrawState(VkCommandBuffer commands, const Material &material) {
    vkCmdSetCullMode(commands, material.cull == Cull::Back ? VK_CULL_MODE_BACK_BIT : material.cull == Cull::Front ? VK_CULL_MODE_FRONT_BIT : VK_CULL_MODE_NONE);
    vkCmdSetDepthWriteEnable(commands, material.depth_write ? VK_TRUE : VK_FALSE);
    vkCmdSetDepthCompareOp(commands, material.depth_test == DepthTest::Never           ? VK_COMPARE_OP_NEVER
                                     : material.depth_test == DepthTest::Always        ? VK_COMPARE_OP_ALWAYS
                                     : material.depth_test == DepthTest::NearerOrEqual ? VK_COMPARE_OP_GREATER_OR_EQUAL
                                                                                       : VK_COMPARE_OP_GREATER);
    const bool in_shadow = material.shadow_volume == ShadowVolume::InShadow;
    const VkStencilOp pass = material.shadow_volume == ShadowVolume::Enter ? VK_STENCIL_OP_INCREMENT_AND_CLAMP
                             : material.shadow_volume == ShadowVolume::Leave ? VK_STENCIL_OP_DECREMENT_AND_CLAMP
                                                                             : VK_STENCIL_OP_KEEP;
    vkCmdSetStencilTestEnable(commands, material.shadow_volume != ShadowVolume::None ? VK_TRUE : VK_FALSE);
    vkCmdSetStencilOp(commands, VK_STENCIL_FACE_FRONT_AND_BACK, VK_STENCIL_OP_KEEP, pass, VK_STENCIL_OP_KEEP, in_shadow ? VK_COMPARE_OP_NOT_EQUAL : VK_COMPARE_OP_ALWAYS);
    vkCmdSetStencilCompareMask(commands, VK_STENCIL_FACE_FRONT_AND_BACK, 0xFF);
    vkCmdSetStencilWriteMask(commands, VK_STENCIL_FACE_FRONT_AND_BACK, in_shadow ? 0x00 : 0xFF);
    vkCmdSetStencilReference(commands, VK_STENCIL_FACE_FRONT_AND_BACK, 0);
}

VkPipeline Pipelines::MakeMaterial(const PipelineKey &key) const {
    const auto [blend_mode, writes_color, lines, mesh, interface] = key;
    std::array<VkPipelineShaderStageCreateInfo, 2> stages = {};
    stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = mesh ? mesh_module_ : vertex_module_;
    stages[0].pName = "main";
    stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragment_module_;
    stages[1].pName = "main";
    VkVertexInputBindingDescription binding = {0, static_cast<std::uint32_t>(mesh ? sizeof(GpuVertex3D) : sizeof(GpuVertex)), VK_VERTEX_INPUT_RATE_VERTEX};
    const std::array<VkVertexInputAttributeDescription, 4> attributes =
        mesh ? std::array<VkVertexInputAttributeDescription, 4>{{{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(GpuVertex3D, px)},
                                                                 {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(GpuVertex3D, nx)},
                                                                 {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(GpuVertex3D, u)},
                                                                 {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(GpuVertex3D, r)}}}
             : std::array<VkVertexInputAttributeDescription, 4>{{{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(GpuVertex, x)},
                                                                 {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(GpuVertex, u)},
                                                                 {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(GpuVertex, r)},
                                                                 {3, 0, VK_FORMAT_R32_SFLOAT, offsetof(GpuVertex, fog)}}};
    VkPipelineVertexInputStateCreateInfo input = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    input.vertexBindingDescriptionCount = 1;
    input.pVertexBindingDescriptions = &binding;
    input.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size());
    input.pVertexAttributeDescriptions = attributes.data();
    VkPipelineInputAssemblyStateCreateInfo assembly = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = lines ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1.0f;
    // Depth, culling and the stencil are set with each draw (SetDrawState), so that one pipeline serves every setting of them.
    VkPipelineDepthStencilStateCreateInfo depth = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    depth.depthTestEnable = VK_TRUE;
    VkPipelineMultisampleStateCreateInfo multisample = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineColorBlendAttachmentState blend = {};
    blend.colorWriteMask = writes_color ? 0xFu : 0u;
    blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    blend.alphaBlendOp = VK_BLEND_OP_ADD;
    blend.colorBlendOp = VK_BLEND_OP_ADD;
    blend.blendEnable = blend_mode == Blend::Opaque ? VK_FALSE : VK_TRUE;
    switch (blend_mode) {
        case Blend::Opaque:
            break;
        case Blend::Alpha:
            blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
            blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            break;
        case Blend::Additive:
            blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
            blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
            break;
        case Blend::AddFixed:
            blend.srcColorBlendFactor = VK_BLEND_FACTOR_CONSTANT_COLOR;
            blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
            break;
        case Blend::Subtractive:
            blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
            blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
            blend.colorBlendOp = VK_BLEND_OP_REVERSE_SUBTRACT;
            break;
        case Blend::Darken:
            blend.srcColorBlendFactor = VK_BLEND_FACTOR_ZERO;
            blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            break;
        case Blend::Screen:
            blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
            blend.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
            break;
        case Blend::AlphaOnly:
            blend.srcColorBlendFactor = VK_BLEND_FACTOR_ZERO;
            blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
            break;
    }
    // In the interface's target alpha is how much is covered: an alpha blend covers by its alpha more, what's added covers nothing more, and an opaque draw (kSolidAlpha) covers it all.
    if (interface) {
        blend.blendEnable = VK_TRUE;
        if (blend_mode == Blend::Opaque) {
            blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
            blend.dstColorBlendFactor = VK_BLEND_FACTOR_ZERO;
            blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        } else if (blend_mode == Blend::Alpha) {
            blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        } else {
            blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
            blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        }
    }
    VkPipelineColorBlendStateCreateInfo color_blend = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    color_blend.attachmentCount = 1;
    color_blend.pAttachments = &blend;
    const std::array dynamics = {VK_DYNAMIC_STATE_VIEWPORT,           VK_DYNAMIC_STATE_SCISSOR,           VK_DYNAMIC_STATE_BLEND_CONSTANTS,
                                 VK_DYNAMIC_STATE_CULL_MODE,          VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE, VK_DYNAMIC_STATE_DEPTH_COMPARE_OP,
                                 VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE, VK_DYNAMIC_STATE_STENCIL_OP,        VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,
                                 VK_DYNAMIC_STATE_STENCIL_WRITE_MASK, VK_DYNAMIC_STATE_STENCIL_REFERENCE};
    VkPipelineDynamicStateCreateInfo dynamic = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = static_cast<std::uint32_t>(dynamics.size());
    dynamic.pDynamicStates = dynamics.data();
    VkPipelineRenderingCreateInfo rendering = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &kSceneFormat;
    rendering.depthAttachmentFormat = kDepthFormat;
    rendering.stencilAttachmentFormat = kDepthFormat;
    VkGraphicsPipelineCreateInfo info = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    info.pNext = &rendering;
    info.stageCount = static_cast<std::uint32_t>(stages.size());
    info.pStages = stages.data();
    info.pVertexInputState = &input;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &multisample;
    info.pDepthStencilState = &depth;
    info.pColorBlendState = &color_blend;
    info.pDynamicState = &dynamic;
    info.layout = pipeline_layout_;
    VkPipeline pipeline = VK_NULL_HANDLE;
    Check(vkCreateGraphicsPipelines(device_, cache_, 1, &info, nullptr, &pipeline), "vkCreateGraphicsPipelines");
    return pipeline;
}

void Pipelines::MakeAhead() {
    std::vector<PipelineKey> keys;
    for (int blend = 0; blend <= static_cast<int>(Blend::AlphaOnly); blend++) {
        for (const bool writes_color : {false, true}) {
            for (const bool lines : {false, true}) {
                for (const bool mesh : {false, true}) {
                    keys.emplace_back(static_cast<Blend>(blend), writes_color, lines, mesh, false);
                }
                if (InterfaceHolds(static_cast<Blend>(blend))) {
                    keys.emplace_back(static_cast<Blend>(blend), writes_color, lines, false, true);
                    if (!lines) {
                        keys.emplace_back(static_cast<Blend>(blend), writes_color, false, true, true); // the interface's own 3D
                    }
                }
            }
        }
    }
    std::vector<VkPipeline>  made(keys.size(), VK_NULL_HANDLE);
    std::atomic<std::size_t> next = 0;
    std::exception_ptr       failed;
    std::mutex               failing;
    const auto               work = [&] {
        for (std::size_t i = next.fetch_add(1); i < keys.size(); i = next.fetch_add(1)) {
            try {
                made[i] = MakeMaterial(keys[i]);
            } catch (...) {
                const std::scoped_lock lock(failing);
                failed = failed ? failed : std::current_exception();
            }
        }
    };
    {
        std::vector<std::jthread> threads;
        const unsigned            count = std::clamp(std::thread::hardware_concurrency(), 1u, kMostMakers) - 1;
        for (unsigned i = 0; i < count; i++) {
            threads.emplace_back(work);
        }
        work();
    }
    for (std::size_t i = 0; i < keys.size(); i++) {
        if (made[i] != VK_NULL_HANDLE) {
            pipelines_[keys[i]] = made[i];
        }
    }
    if (failed) {
        std::rethrow_exception(failed);
    }
}

} // namespace noktus
