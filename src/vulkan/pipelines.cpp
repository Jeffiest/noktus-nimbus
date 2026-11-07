#include "vulkan/pipelines.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

#include "draw2d_frag.h"
#include "draw2d_vert.h"
#include "mesh_vert.h"
#include "output_frag.h"
#include "output_vert.h"
#include "vulkan/gpu.hpp"

namespace noktus {

Pipelines::Pipelines(VkDevice device) : device_(device) {
    vertex_module_ = Module(k_draw2d_vert, sizeof(k_draw2d_vert));
    mesh_module_ = Module(k_mesh_vert, sizeof(k_mesh_vert));
    fragment_module_ = Module(k_draw2d_frag, sizeof(k_draw2d_frag));
    output_vertex_module_ = Module(k_output_vert, sizeof(k_output_vert));
    output_fragment_module_ = Module(k_output_frag, sizeof(k_output_frag));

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
}

Pipelines::~Pipelines() {
    for (auto &[key, pipeline] : pipelines_) {
        vkDestroyPipeline(device_, pipeline, nullptr);
    }
    for (auto &[format, pipeline] : output_pipelines_) {
        vkDestroyPipeline(device_, pipeline, nullptr);
    }
    for (auto &[key, sampler] : samplers_) {
        vkDestroySampler(device_, sampler, nullptr);
    }
    vkDestroyPipelineLayout(device_, pipeline_layout_, nullptr);
    vkDestroyDescriptorSetLayout(device_, set_layout_, nullptr);
    vkDestroyShaderModule(device_, vertex_module_, nullptr);
    vkDestroyShaderModule(device_, mesh_module_, nullptr);
    vkDestroyShaderModule(device_, fragment_module_, nullptr);
    vkDestroyShaderModule(device_, output_vertex_module_, nullptr);
    vkDestroyShaderModule(device_, output_fragment_module_, nullptr);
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

VkPipeline Pipelines::Output(VkFormat format) {
    const auto found = output_pipelines_.find(format);
    if (found != output_pipelines_.end()) {
        return found->second;
    }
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
    Check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline), "vkCreateGraphicsPipelines");
    output_pipelines_[format] = pipeline;
    return pipeline;
}

VkPipeline Pipelines::For(const Material &material, bool lines, bool mesh) {
    const auto key = std::make_tuple(material.blend, material.writes_color, lines, mesh, material.depth_test, material.depth_write, material.cull,
                                     material.shadow_volume);
    const auto found = pipelines_.find(key);
    if (found != pipelines_.end()) {
        return found->second;
    }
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
    raster.cullMode = material.cull == Cull::Back ? VK_CULL_MODE_BACK_BIT : material.cull == Cull::Front ? VK_CULL_MODE_FRONT_BIT : VK_CULL_MODE_NONE;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1.0f;
    VkPipelineDepthStencilStateCreateInfo depth = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    depth.depthTestEnable = VK_TRUE;
    depth.depthWriteEnable = material.depth_write ? VK_TRUE : VK_FALSE;
    depth.depthCompareOp = material.depth_test == DepthTest::Never           ? VK_COMPARE_OP_NEVER
                           : material.depth_test == DepthTest::Always        ? VK_COMPARE_OP_ALWAYS
                           : material.depth_test == DepthTest::NearerOrEqual ? VK_COMPARE_OP_GREATER_OR_EQUAL
                                                                             : VK_COMPARE_OP_GREATER;
    if (material.shadow_volume != ShadowVolume::None) {
        VkStencilOpState stencil = {};
        stencil.failOp = VK_STENCIL_OP_KEEP;
        stencil.depthFailOp = VK_STENCIL_OP_KEEP;
        stencil.compareMask = 0xFF;
        if (material.shadow_volume == ShadowVolume::InShadow) {
            stencil.passOp = VK_STENCIL_OP_KEEP;
            stencil.compareOp = VK_COMPARE_OP_NOT_EQUAL;
        } else {
            stencil.passOp = material.shadow_volume == ShadowVolume::Enter ? VK_STENCIL_OP_INCREMENT_AND_CLAMP : VK_STENCIL_OP_DECREMENT_AND_CLAMP;
            stencil.compareOp = VK_COMPARE_OP_ALWAYS;
            stencil.writeMask = 0xFF;
        }
        depth.stencilTestEnable = VK_TRUE;
        depth.front = stencil;
        depth.back = stencil;
    }
    VkPipelineMultisampleStateCreateInfo multisample = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineColorBlendAttachmentState blend = {};
    blend.colorWriteMask = material.writes_color ? 0xFu : 0u;
    blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    blend.alphaBlendOp = VK_BLEND_OP_ADD;
    blend.colorBlendOp = VK_BLEND_OP_ADD;
    blend.blendEnable = material.blend == Blend::Opaque ? VK_FALSE : VK_TRUE;
    switch (material.blend) {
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
    VkPipelineColorBlendStateCreateInfo color_blend = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    color_blend.attachmentCount = 1;
    color_blend.pAttachments = &blend;
    const std::array<VkDynamicState, 3> dynamics = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_BLEND_CONSTANTS};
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
    Check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline), "vkCreateGraphicsPipelines");
    pipelines_[key] = pipeline;
    return pipeline;
}

} // namespace noktus
