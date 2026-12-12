#include "vulkan/pipelines.hpp"

#include <algorithm>
#include <cmath>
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

#include "bloom_down_frag.h"
#include "bloom_up_frag.h"
#include "cluster_comp.h"
#include "skin_comp.h"
#include "depth_copy_frag.h"
#include "draw2d_frag.h"
#include "draw2d_frag_motion.h"
#include "draw2d_vert.h"
#include "draw2d_vert_motion.h"
#include "finish_comp.h"
#include "focus_blur_frag.h"
#include "focus_down_frag.h"
#include "focus_lay_frag.h"
#include "fire_frag.h"
#include "glow_frag.h"
#include "haze_frag.h"
#include "heat_frag.h"
#include "interface_frag.h"
#include "interface_frag_motion.h"
#include "mesh_frag.h"
#include "mesh_frag_motion.h"
#include "mesh_frag_refract.h"
#include "mesh_frag_project.h"
#include "mesh_frag_depth.h"
#include "mesh_frag_early.h"
#include "mesh_frag_early_motion.h"
#include "mesh_vert.h"
#include "mesh_vert_motion.h"
#include "mesh_vert_pulled.h"
#include "mesh_vert_pulled_motion.h"
#include "motion_view_frag.h"
#include "occlusion_blur_frag.h"
#include "occlusion_frag.h"
#include "output_frag.h"
#include "output_vert.h"
#include "shadow_fog_frag.h"
#include "shadow_frag.h"
#include "shadow_frag_mask.h"
#include "shadow_vert.h"
#include "shadow_vert_cut.h"
#include "sky_cube_comp.h"
#include "mips_comp.h"
#include "grass_comp.h"
#include "trail_comp.h"
#include "ground_map_vert.h"
#include "ground_map_frag.h"
#include "smaa_blend_frag.h"
#include "smaa_edges_frag.h"
#include "smaa_weights_frag.h"
#include "taa_resolve_frag.h"
#include "taa_sharpen_frag.h"
#include "fsr_keep_frag.h"
#include "vulkan/gpu.hpp"

namespace noktus {

Pipelines::Pipelines(VkDevice device, VkPhysicalDevice physical, std::filesystem::path cache_file, bool motion)
    : device_(device), cache_file_(std::move(cache_file)), motion_(motion) {
    OpenCache(physical);
    vertex_module_ = Module(k_draw2d_vert, sizeof(k_draw2d_vert));
    mesh_module_ = Module(k_mesh_vert, sizeof(k_mesh_vert));
    mesh_pulled_module_ = Module(k_mesh_vert_pulled, sizeof(k_mesh_vert_pulled));
    fragment_module_ = Module(k_draw2d_frag, sizeof(k_draw2d_frag));
    mesh_fragment_module_ = Module(k_mesh_frag, sizeof(k_mesh_frag));
    mesh_fragment_refract_module_ = Module(k_mesh_frag_refract, sizeof(k_mesh_frag_refract));
    mesh_fragment_project_module_ = Module(k_mesh_frag_project, sizeof(k_mesh_frag_project));
    mesh_fragment_depth_module_ = Module(k_mesh_frag_depth, sizeof(k_mesh_frag_depth));
    mesh_fragment_early_module_ = Module(k_mesh_frag_early, sizeof(k_mesh_frag_early));
    output_vertex_module_ = Module(k_output_vert, sizeof(k_output_vert));
    output_fragment_module_ = Module(k_output_frag, sizeof(k_output_frag));
    interface_module_ = Module(k_interface_frag, sizeof(k_interface_frag));
    if (motion_) {
        vertex_motion_module_ = Module(k_draw2d_vert_motion, sizeof(k_draw2d_vert_motion));
        mesh_motion_module_ = Module(k_mesh_vert_motion, sizeof(k_mesh_vert_motion));
        mesh_pulled_motion_module_ = Module(k_mesh_vert_pulled_motion, sizeof(k_mesh_vert_pulled_motion));
        fragment_motion_module_ = Module(k_draw2d_frag_motion, sizeof(k_draw2d_frag_motion));
        mesh_fragment_motion_module_ = Module(k_mesh_frag_motion, sizeof(k_mesh_frag_motion));
        mesh_fragment_early_motion_module_ = Module(k_mesh_frag_early_motion, sizeof(k_mesh_frag_early_motion));
        interface_motion_module_ = Module(k_interface_frag_motion, sizeof(k_interface_frag_motion));
        motion_view_module_ = Module(k_motion_view_frag, sizeof(k_motion_view_frag));
        taa_resolve_module_ = Module(k_taa_resolve_frag, sizeof(k_taa_resolve_frag));
        taa_sharpen_module_ = Module(k_taa_sharpen_frag, sizeof(k_taa_sharpen_frag));
        fsr_keep_module_ = Module(k_fsr_keep_frag, sizeof(k_fsr_keep_frag));
        smaa_edges_module_ = Module(k_smaa_edges_frag, sizeof(k_smaa_edges_frag));
        smaa_weights_module_ = Module(k_smaa_weights_frag, sizeof(k_smaa_weights_frag));
        smaa_blend_module_ =
            Module(k_smaa_blend_frag, sizeof(k_smaa_blend_frag));
    }

    std::array<VkDescriptorSetLayoutBinding, 13> bindings = {};
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT; // the mesh fragment shader lights each pixel from it
    bindings[2].binding = 2; // the point lights and their clusters (lights.glsl), for meshes
    bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[2].descriptorCount = 1;
    bindings[2].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[3].binding = 3; // the sun's shadow map, for meshes
    bindings[3].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[3].descriptorCount = 1;
    bindings[3].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[4].binding = 4; // the scene's depth, for water drawn from what's behind it
    bindings[4].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[4].descriptorCount = 1;
    bindings[4].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[5].binding = 5; // and its planar reflection
    bindings[5].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[5].descriptorCount = 1;
    bindings[5].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[6].binding = 6; // and the generic environment, a cube map, where its reflections find nothing else
    bindings[6].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[6].descriptorCount = 1;
    bindings[6].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[7].binding = 7; // a lit mesh's ambient occlusion
    bindings[7].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[7].descriptorCount = 1;
    bindings[7].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[8].binding = 8; // water's own pattern (MeshDraw::water_pattern)
    bindings[8].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[8].descriptorCount = 1;
    bindings[8].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[9].binding = 9; // a lit mesh's normal map (MeshDraw::detail_normal)
    bindings[9].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[9].descriptorCount = 1;
    bindings[9].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[10].binding = 10; // and its occlusion map (MeshDraw::detail_occlusion)
    bindings[10].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[10].descriptorCount = 1;
    bindings[10].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[11].binding = 11; // ground grass's blades' records, which its vertex shader builds them from (mesh.vert's PULLED)
    bindings[11].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[11].descriptorCount = 1;
    bindings[11].stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    bindings[12].binding = 12; // a path's map (MeshDraw::path_map)
    bindings[12].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[12].descriptorCount = 1;
    bindings[12].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo layout = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layout.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    layout.bindingCount = static_cast<std::uint32_t>(bindings.size());
    layout.pBindings = bindings.data();
    Check(vkCreateDescriptorSetLayout(device_, &layout, nullptr, &set_layout_), "vkCreateDescriptorSetLayout");
    const std::array<VkPushConstantRange, 2> pushes = {{{VK_SHADER_STAGE_FRAGMENT_BIT, 0, static_cast<std::uint32_t>(std::max(sizeof(SurfaceConstants), sizeof(OutputConstants)))},
                                                        {VK_SHADER_STAGE_VERTEX_BIT, kJitterOffset, sizeof(float) * 2}}};
    VkPipelineLayoutCreateInfo pipeline = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pipeline.setLayoutCount = 1;
    pipeline.pSetLayouts = &set_layout_;
    pipeline.pushConstantRangeCount = static_cast<std::uint32_t>(pushes.size());
    pipeline.pPushConstantRanges = pushes.data();
    Check(vkCreatePipelineLayout(device_, &pipeline, nullptr, &pipeline_layout_), "vkCreatePipelineLayout");
    // The full-frame passes after the scene, which read several images at once.
    std::array<VkDescriptorSetLayoutBinding, kFullFrameImages> reads = {};
    for (std::uint32_t i = 0; i < kFullFrameImages; i++) {
        reads[i].binding = i;
        reads[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        reads[i].descriptorCount = 1;
        reads[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo full_frame = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    full_frame.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    full_frame.bindingCount = static_cast<std::uint32_t>(reads.size());
    full_frame.pBindings = reads.data();
    Check(vkCreateDescriptorSetLayout(device_, &full_frame, nullptr, &full_frame_set_layout_), "vkCreateDescriptorSetLayout");
    const VkPushConstantRange full_frame_push = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, kFullFrameConstantBytes};
    pipeline.pSetLayouts = &full_frame_set_layout_;
    pipeline.pushConstantRangeCount = 1;
    pipeline.pPushConstantRanges = &full_frame_push;
    Check(vkCreatePipelineLayout(device_, &pipeline, nullptr, &full_frame_layout_), "vkCreatePipelineLayout");
    // The finish, which reads and writes the screen in place.
    std::array<VkDescriptorSetLayoutBinding, 2> finish_bindings = {};
    finish_bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    finish_bindings[0].descriptorCount = 1;
    finish_bindings[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    finish_bindings[1].binding = 1; // bloom's largest level, added in the same pass
    finish_bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    finish_bindings[1].descriptorCount = 1;
    finish_bindings[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    VkDescriptorSetLayoutCreateInfo finish = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    finish.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    finish.bindingCount = static_cast<std::uint32_t>(finish_bindings.size());
    finish.pBindings = finish_bindings.data();
    Check(vkCreateDescriptorSetLayout(device_, &finish, nullptr, &finish_set_layout_), "vkCreateDescriptorSetLayout");
    const VkPushConstantRange finish_push = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(FinishConstants)};
    pipeline.pSetLayouts = &finish_set_layout_;
    pipeline.pPushConstantRanges = &finish_push;
    Check(vkCreatePipelineLayout(device_, &pipeline, nullptr, &finish_layout_), "vkCreatePipelineLayout");
    finish_module_ = Module(k_finish_comp, sizeof(k_finish_comp));
    VkComputePipelineCreateInfo compute = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    compute.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    compute.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    compute.stage.module = finish_module_;
    compute.stage.pName = "main";
    compute.layout = finish_layout_;
    Check(vkCreateComputePipelines(device_, cache_, 1, &compute, nullptr, &finish_), "vkCreateComputePipelines");
    // The point lights' clusters, sorted into the grid of the view (lights.glsl).
    VkDescriptorSetLayoutBinding cluster_binding = {};
    cluster_binding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    cluster_binding.descriptorCount = 1;
    cluster_binding.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    VkDescriptorSetLayoutCreateInfo cluster_set = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    cluster_set.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    cluster_set.bindingCount = 1;
    cluster_set.pBindings = &cluster_binding;
    Check(vkCreateDescriptorSetLayout(device_, &cluster_set, nullptr, &cluster_set_layout_), "vkCreateDescriptorSetLayout");
    pipeline.pSetLayouts = &cluster_set_layout_;
    pipeline.pushConstantRangeCount = 0;
    pipeline.pPushConstantRanges = nullptr;
    Check(vkCreatePipelineLayout(device_, &pipeline, nullptr, &cluster_layout_), "vkCreatePipelineLayout");
    cluster_module_ = Module(k_cluster_comp, sizeof(k_cluster_comp));
    compute.stage.module = cluster_module_;
    compute.layout = cluster_layout_;
    Check(vkCreateComputePipelines(device_, cache_, 1, &compute, nullptr, &cluster_), "vkCreateComputePipelines");
    // Skinning: a skinned mesh posed on the GPU (skin.comp).
    std::array<VkDescriptorSetLayoutBinding, 5> skin_bindings = {}; // rest, influences, palette, posed, morph targets
    for (std::uint32_t i = 0; i < skin_bindings.size(); i++) {
        skin_bindings[i].binding = i;
        skin_bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        skin_bindings[i].descriptorCount = 1;
        skin_bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo skin_set = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    skin_set.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    skin_set.bindingCount = static_cast<std::uint32_t>(skin_bindings.size());
    skin_set.pBindings = skin_bindings.data();
    Check(vkCreateDescriptorSetLayout(device_, &skin_set, nullptr, &skin_set_layout_), "vkCreateDescriptorSetLayout");
    const VkPushConstantRange skin_push = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(SkinConstants)};
    pipeline.pSetLayouts = &skin_set_layout_;
    pipeline.pushConstantRangeCount = 1;
    pipeline.pPushConstantRanges = &skin_push;
    Check(vkCreatePipelineLayout(device_, &pipeline, nullptr, &skin_layout_), "vkCreatePipelineLayout");
    pipeline.pushConstantRangeCount = 0;
    pipeline.pPushConstantRanges = nullptr;
    skin_module_ = Module(k_skin_comp, sizeof(k_skin_comp));
    compute.stage.module = skin_module_;
    compute.layout = skin_layout_;
    Check(vkCreateComputePipelines(device_, cache_, 1, &compute, nullptr, &skin_), "vkCreateComputePipelines");
    // The generic environment, made from the frame's sky (sky_cube.comp): the cube's faces to write, and the screen's copy to read.
    std::array<VkDescriptorSetLayoutBinding, 3> sky_cube_bindings = {};
    sky_cube_bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    sky_cube_bindings[0].descriptorCount = 1;
    sky_cube_bindings[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    sky_cube_bindings[1].binding = 1;
    sky_cube_bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sky_cube_bindings[1].descriptorCount = 1;
    sky_cube_bindings[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    sky_cube_bindings[2].binding = 2; // the area's probe's face drawn this frame
    sky_cube_bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sky_cube_bindings[2].descriptorCount = 1;
    sky_cube_bindings[2].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    VkDescriptorSetLayoutCreateInfo sky_cube_set = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    sky_cube_set.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    sky_cube_set.bindingCount = static_cast<std::uint32_t>(sky_cube_bindings.size());
    sky_cube_set.pBindings = sky_cube_bindings.data();
    Check(vkCreateDescriptorSetLayout(device_, &sky_cube_set, nullptr, &sky_cube_set_layout_), "vkCreateDescriptorSetLayout");
    const VkPushConstantRange sky_cube_push = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(SkyCubeConstants)};
    pipeline.pSetLayouts = &sky_cube_set_layout_;
    pipeline.pushConstantRangeCount = 1;
    pipeline.pPushConstantRanges = &sky_cube_push;
    Check(vkCreatePipelineLayout(device_, &pipeline, nullptr, &sky_cube_layout_), "vkCreatePipelineLayout");
    sky_cube_module_ = Module(k_sky_cube_comp, sizeof(k_sky_cube_comp));
    compute.stage.module = sky_cube_module_;
    compute.layout = sky_cube_layout_;
    Check(vkCreateComputePipelines(device_, cache_, 1, &compute, nullptr, &sky_cube_), "vkCreateComputePipelines");
    // A texture's next mip level from the one before (mips.comp): the level to read and the level to write, each an image of its own view.
    std::array<VkDescriptorSetLayoutBinding, 2> mips_bindings = {};
    for (std::uint32_t i = 0; i < mips_bindings.size(); i++) {
        mips_bindings[i].binding = i;
        mips_bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        mips_bindings[i].descriptorCount = 1;
        mips_bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo mips_set = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    mips_set.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    mips_set.bindingCount = static_cast<std::uint32_t>(mips_bindings.size());
    mips_set.pBindings = mips_bindings.data();
    Check(vkCreateDescriptorSetLayout(device_, &mips_set, nullptr, &mips_set_layout_), "vkCreateDescriptorSetLayout");
    pipeline.pSetLayouts = &mips_set_layout_;
    pipeline.pushConstantRangeCount = 0;
    pipeline.pPushConstantRanges = nullptr;
    Check(vkCreatePipelineLayout(device_, &pipeline, nullptr, &mips_layout_), "vkCreatePipelineLayout");
    mips_module_ = Module(k_mips_comp, sizeof(k_mips_comp));
    compute.stage.module = mips_module_;
    compute.layout = mips_layout_;
    Check(vkCreateComputePipelines(device_, cache_, 1, &compute, nullptr, &mips_), "vkCreateComputePipelines");
    // Ground grass's blades (grass.comp): a level of the ground map's colour and depth, sampled; the blades' vertices, their places the frame before
    // and the indirect draw, storage buffers; the shelter map; the level's settings.
    std::array<VkDescriptorSetLayoutBinding, 13> grass_bindings = {};
    for (std::uint32_t i = 0; i < grass_bindings.size(); i++) {
        grass_bindings[i].binding = i;
        grass_bindings[i].descriptorType = i < 2 || i == 5 || i >= 10 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER
                                         : i == 6        ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER
                                                         : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        grass_bindings[i].descriptorCount = 1;
        grass_bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo grass_set = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    grass_set.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    grass_set.bindingCount = static_cast<std::uint32_t>(grass_bindings.size());
    grass_set.pBindings = grass_bindings.data();
    Check(vkCreateDescriptorSetLayout(device_, &grass_set, nullptr, &grass_set_layout_), "vkCreateDescriptorSetLayout");
    pipeline.pSetLayouts = &grass_set_layout_;
    pipeline.pushConstantRangeCount = 0;
    pipeline.pPushConstantRanges = nullptr;
    Check(vkCreatePipelineLayout(device_, &pipeline, nullptr, &grass_layout_), "vkCreatePipelineLayout");
    grass_module_ = Module(k_grass_comp, sizeof(k_grass_comp));
    compute.stage.module = grass_module_;
    compute.layout = grass_layout_;
    Check(vkCreateComputePipelines(device_, cache_, 1, &compute, nullptr, &grass_), "vkCreateComputePipelines");
    // Where the grass is pressed (trail.comp): the tick before's, sampled; this tick's, a storage image; the ground map's depth; the pushes.
    std::array<VkDescriptorSetLayoutBinding, 4> trail_bindings = {};
    for (std::uint32_t i = 0; i < trail_bindings.size(); i++) {
        trail_bindings[i].binding = i;
        trail_bindings[i].descriptorType = i == 1 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : i == 3 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        trail_bindings[i].descriptorCount = 1;
        trail_bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo trail_set = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    trail_set.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    trail_set.bindingCount = static_cast<std::uint32_t>(trail_bindings.size());
    trail_set.pBindings = trail_bindings.data();
    Check(vkCreateDescriptorSetLayout(device_, &trail_set, nullptr, &trail_set_layout_), "vkCreateDescriptorSetLayout");
    pipeline.pSetLayouts = &trail_set_layout_;
    Check(vkCreatePipelineLayout(device_, &pipeline, nullptr, &trail_layout_), "vkCreatePipelineLayout");
    trail_module_ = Module(k_trail_comp, sizeof(k_trail_comp));
    compute.stage.module = trail_module_;
    compute.layout = trail_layout_;
    Check(vkCreateComputePipelines(device_, cache_, 1, &compute, nullptr, &trail_), "vkCreateComputePipelines");
    MakeShadowPipeline(physical);
    push_descriptors_ = reinterpret_cast<PFN_vkCmdPushDescriptorSetKHR>(vkGetDeviceProcAddr(device_, "vkCmdPushDescriptorSetKHR"));
    shadow_fog_module_ = Module(k_shadow_fog_frag, sizeof(k_shadow_fog_frag));
    shadow_fog_ = MakeShadowFog();
    depth_copy_module_ = Module(k_depth_copy_frag, sizeof(k_depth_copy_frag));
    depth_copy_ = MakeDepthCopy();
    focus_modules_ = {Module(k_focus_down_frag, sizeof(k_focus_down_frag)), Module(k_focus_blur_frag, sizeof(k_focus_blur_frag)),
                      Module(k_focus_lay_frag, sizeof(k_focus_lay_frag)), Module(k_haze_frag, sizeof(k_haze_frag))};
    focus_down_ = MakeFullFrame(focus_modules_[0], full_frame_layout_, false, kSceneFormat);
    focus_blur_ = MakeFullFrame(focus_modules_[1], full_frame_layout_, false, kSceneFormat);
    focus_lay_ = MakeFullFrame(focus_modules_[2], full_frame_layout_, true, kSceneFormat);
    haze_ = MakeFullFrame(focus_modules_[3], full_frame_layout_, true, kSceneFormat);
    heat_module_ = Module(k_heat_frag, sizeof(k_heat_frag));
    heat_ = MakeFullFrame(heat_module_, full_frame_layout_, true, kSceneFormat);
    occlusion_modules_ = {Module(k_occlusion_frag, sizeof(k_occlusion_frag)), Module(k_occlusion_blur_frag, sizeof(k_occlusion_blur_frag))};
    occlusion_ = MakeFullFrame(occlusion_modules_[0], full_frame_layout_, false, kSceneFormat);
    occlusion_blur_ = MakeFullFrame(occlusion_modules_[1], full_frame_layout_, false, kSceneFormat);
    bloom_modules_ = {Module(k_bloom_down_frag, sizeof(k_bloom_down_frag)), Module(k_bloom_up_frag, sizeof(k_bloom_up_frag))};
    bloom_down_ = MakeFullFrame(bloom_modules_[0], full_frame_layout_, false, kSceneFormat);
    bloom_up_ = MakeFullFrame(bloom_modules_[1], full_frame_layout_, true, kSceneFormat, true);
    glow_module_ = Module(k_glow_frag, sizeof(k_glow_frag));
    glow_ = MakeFullFrame(glow_module_, full_frame_layout_, true, kSceneFormat, true);
    fire_module_ = Module(k_fire_frag, sizeof(k_fire_frag));
    fire_ = MakeFullFrame(fire_module_, full_frame_layout_, true, kSceneFormat, true);
    MakeAhead();
    composite_ = MakeComposite(false);
    if (motion_) {
        composite_motion_ = MakeComposite(true);
        motion_view_ = MakeFullFrame(motion_view_module_, pipeline_layout_, true, kSceneFormat);
        taa_resolve_ = MakeFullFrame(taa_resolve_module_, full_frame_layout_, false, kSceneFormat);
        taa_sharpen_ = MakeFullFrame(taa_sharpen_module_, full_frame_layout_, false, kSceneFormat);
        fsr_keep_ = MakeFullFrame(fsr_keep_module_, full_frame_layout_, true, kSceneFormat);
        smaa_edges_ = MakeFullFrame(smaa_edges_module_, full_frame_layout_, false, kSmaaEdgesFormat);
        smaa_weights_ = MakeFullFrame(smaa_weights_module_, full_frame_layout_, false, kSmaaWeightsFormat);
        smaa_blend_ = MakeFullFrame(smaa_blend_module_, full_frame_layout_,
                                    false, kSceneFormat);
    }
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
    vkDestroyPipeline(device_, composite_motion_, nullptr);
    vkDestroyPipeline(device_, motion_view_, nullptr);
    vkDestroyPipeline(device_, taa_resolve_, nullptr);
    vkDestroyPipeline(device_, taa_sharpen_, nullptr);
    vkDestroyPipeline(device_, fsr_keep_, nullptr);
    vkDestroyPipeline(device_, smaa_edges_, nullptr);
    vkDestroyPipeline(device_, smaa_weights_, nullptr);
    vkDestroyPipeline(device_, smaa_blend_, nullptr);
    vkDestroyPipeline(device_, finish_, nullptr);
    vkDestroyPipeline(device_, cluster_, nullptr);
    vkDestroyPipeline(device_, skin_, nullptr);
    vkDestroyPipeline(device_, sky_cube_, nullptr);
    vkDestroyPipeline(device_, mips_, nullptr);
    vkDestroyPipeline(device_, grass_, nullptr);
    vkDestroyPipeline(device_, trail_, nullptr);
    vkDestroyPipelineLayout(device_, trail_layout_, nullptr);
    vkDestroyDescriptorSetLayout(device_, trail_set_layout_, nullptr);
    vkDestroyShaderModule(device_, trail_module_, nullptr);
    vkDestroyPipelineLayout(device_, grass_layout_, nullptr);
    vkDestroyDescriptorSetLayout(device_, grass_set_layout_, nullptr);
    vkDestroyShaderModule(device_, grass_module_, nullptr);
    vkDestroyPipeline(device_, ground_map_, nullptr);
    vkDestroyPipelineLayout(device_, ground_map_layout_, nullptr);
    vkDestroyDescriptorSetLayout(device_, ground_map_set_layout_, nullptr);
    vkDestroyShaderModule(device_, ground_map_vertex_module_, nullptr);
    vkDestroyShaderModule(device_, ground_map_fragment_module_, nullptr);
    vkDestroyPipeline(device_, shadow_, nullptr);
    vkDestroyPipeline(device_, occlusion_depth_, nullptr);
    vkDestroyPipeline(device_, occlusion_, nullptr);
    vkDestroyPipeline(device_, occlusion_blur_, nullptr);
    for (const VkShaderModule module : occlusion_modules_) {
        vkDestroyShaderModule(device_, module, nullptr);
    }
    vkDestroyShaderModule(device_, occlusion_mask_module_, nullptr);
    vkDestroyPipelineLayout(device_, shadow_layout_, nullptr);
    vkDestroyDescriptorSetLayout(device_, shadow_set_layout_, nullptr);
    vkDestroyShaderModule(device_, shadow_vertex_module_, nullptr);
    vkDestroyShaderModule(device_, shadow_fragment_module_, nullptr);
    vkDestroySampler(device_, shadow_sampler_, nullptr);
    vkDestroyPipeline(device_, shadow_fog_, nullptr);
    vkDestroyPipeline(device_, depth_copy_, nullptr);
    vkDestroyPipeline(device_, heat_, nullptr);
    vkDestroyPipeline(device_, glow_, nullptr);
    vkDestroyShaderModule(device_, glow_module_, nullptr);
    vkDestroyPipeline(device_, fire_, nullptr);
    vkDestroyShaderModule(device_, fire_module_, nullptr);
    for (const VkPipeline pipeline : {focus_down_, focus_blur_, focus_lay_, haze_, bloom_down_, bloom_up_}) {
        vkDestroyPipeline(device_, pipeline, nullptr);
    }
    for (const VkShaderModule module : focus_modules_) {
        vkDestroyShaderModule(device_, module, nullptr);
    }
    for (const VkShaderModule module : bloom_modules_) {
        vkDestroyShaderModule(device_, module, nullptr);
    }
    vkDestroyShaderModule(device_, shadow_fog_module_, nullptr);
    vkDestroyShaderModule(device_, depth_copy_module_, nullptr);
    vkDestroyShaderModule(device_, heat_module_, nullptr);
    for (auto &[key, sampler] : samplers_) {
        vkDestroySampler(device_, sampler, nullptr);
    }
    vkDestroyPipelineCache(device_, cache_, nullptr);
    vkDestroyPipelineLayout(device_, pipeline_layout_, nullptr);
    vkDestroyDescriptorSetLayout(device_, set_layout_, nullptr);
    vkDestroyPipelineLayout(device_, full_frame_layout_, nullptr);
    vkDestroyDescriptorSetLayout(device_, full_frame_set_layout_, nullptr);
    vkDestroyPipelineLayout(device_, finish_layout_, nullptr);
    vkDestroyDescriptorSetLayout(device_, finish_set_layout_, nullptr);
    vkDestroyShaderModule(device_, finish_module_, nullptr);
    vkDestroyPipelineLayout(device_, cluster_layout_, nullptr);
    vkDestroyDescriptorSetLayout(device_, cluster_set_layout_, nullptr);
    vkDestroyShaderModule(device_, cluster_module_, nullptr);
    vkDestroyPipelineLayout(device_, skin_layout_, nullptr);
    vkDestroyDescriptorSetLayout(device_, skin_set_layout_, nullptr);
    vkDestroyShaderModule(device_, skin_module_, nullptr);
    vkDestroyPipelineLayout(device_, sky_cube_layout_, nullptr);
    vkDestroyDescriptorSetLayout(device_, sky_cube_set_layout_, nullptr);
    vkDestroyShaderModule(device_, sky_cube_module_, nullptr);
    vkDestroyPipelineLayout(device_, mips_layout_, nullptr);
    vkDestroyDescriptorSetLayout(device_, mips_set_layout_, nullptr);
    vkDestroyShaderModule(device_, mips_module_, nullptr);
    vkDestroyShaderModule(device_, vertex_module_, nullptr);
    vkDestroyShaderModule(device_, mesh_module_, nullptr);
    vkDestroyShaderModule(device_, fragment_module_, nullptr);
    vkDestroyShaderModule(device_, mesh_fragment_module_, nullptr);
    vkDestroyShaderModule(device_, mesh_fragment_refract_module_, nullptr);
    vkDestroyShaderModule(device_, mesh_fragment_project_module_, nullptr);
    vkDestroyShaderModule(device_, mesh_fragment_depth_module_, nullptr);
    vkDestroyShaderModule(device_, mesh_fragment_early_module_, nullptr);
    vkDestroyShaderModule(device_, mesh_fragment_early_motion_module_, nullptr);
    vkDestroyShaderModule(device_, output_vertex_module_, nullptr);
    vkDestroyShaderModule(device_, output_fragment_module_, nullptr);
    vkDestroyShaderModule(device_, interface_module_, nullptr);
    vkDestroyShaderModule(device_, vertex_motion_module_, nullptr);
    vkDestroyShaderModule(device_, mesh_motion_module_, nullptr);
    vkDestroyShaderModule(device_, mesh_pulled_module_, nullptr);
    vkDestroyShaderModule(device_, mesh_pulled_motion_module_, nullptr);
    vkDestroyShaderModule(device_, fragment_motion_module_, nullptr);
    vkDestroyShaderModule(device_, mesh_fragment_motion_module_, nullptr);
    vkDestroyShaderModule(device_, interface_motion_module_, nullptr);
    vkDestroyShaderModule(device_, motion_view_module_, nullptr);
    vkDestroyShaderModule(device_, taa_resolve_module_, nullptr);
    vkDestroyShaderModule(device_, taa_sharpen_module_, nullptr);
    vkDestroyShaderModule(device_, fsr_keep_module_, nullptr);
    vkDestroyShaderModule(device_, smaa_edges_module_, nullptr);
    vkDestroyShaderModule(device_, smaa_weights_module_, nullptr);
    vkDestroyShaderModule(device_, smaa_blend_module_, nullptr);
}

VkShaderModule Pipelines::Module(const std::uint32_t *code, std::size_t bytes) const {
    VkShaderModuleCreateInfo info = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = bytes;
    info.pCode = code;
    VkShaderModule module = VK_NULL_HANDLE;
    Check(vkCreateShaderModule(device_, &info, nullptr, &module), "vkCreateShaderModule");
    return module;
}

// The sun's shadow casters (shadow.vert, shadow.frag): depth alone, into one layer of the shadow map; and the sampler the receivers compare with.
void Pipelines::MakeShadowPipeline(VkPhysicalDevice physical) {
    VkDescriptorSetLayoutBinding albedo = {};
    albedo.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    albedo.descriptorCount = 1;
    albedo.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo set = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    set.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    set.bindingCount = 1;
    set.pBindings = &albedo;
    Check(vkCreateDescriptorSetLayout(device_, &set, nullptr, &shadow_set_layout_), "vkCreateDescriptorSetLayout");
    const VkPushConstantRange  push = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(ShadowConstants)};
    VkPipelineLayoutCreateInfo layout = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.setLayoutCount = 1;
    layout.pSetLayouts = &shadow_set_layout_;
    layout.pushConstantRangeCount = 1;
    layout.pPushConstantRanges = &push;
    Check(vkCreatePipelineLayout(device_, &layout, nullptr, &shadow_layout_), "vkCreatePipelineLayout");
    VkPhysicalDeviceFeatures features = {};
    vkGetPhysicalDeviceFeatures(physical, &features); // as the device was made with (Gpu::ClipDistance)
    shadow_vertex_module_ = features.shaderClipDistance == VK_TRUE ? Module(k_shadow_vert_cut, sizeof(k_shadow_vert_cut)) : Module(k_shadow_vert, sizeof(k_shadow_vert));
    shadow_fragment_module_ = Module(k_shadow_frag, sizeof(k_shadow_frag));

    std::array<VkPipelineShaderStageCreateInfo, 2> stages = {};
    stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = shadow_vertex_module_;
    stages[0].pName = "main";
    stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = shadow_fragment_module_;
    stages[1].pName = "main";
    const VkVertexInputBindingDescription                  binding = {0, sizeof(GpuVertex3D), VK_VERTEX_INPUT_RATE_VERTEX};
    const std::array<VkVertexInputAttributeDescription, 4> attributes = {{{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(GpuVertex3D, px)},
                                                                          {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(GpuVertex3D, nx)},
                                                                          {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(GpuVertex3D, u)},
                                                                          {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(GpuVertex3D, r)}}};
    VkPipelineVertexInputStateCreateInfo input = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    input.vertexBindingDescriptionCount = 1;
    input.pVertexBindingDescriptions = &binding;
    input.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size());
    input.pVertexAttributeDescriptions = attributes.data();
    VkPipelineInputAssemblyStateCreateInfo assembly = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.cullMode = VK_CULL_MODE_NONE; // the game's meshes are often open, or face either way
    raster.depthBiasEnable = VK_TRUE;    // set with each cascade, as its texels' size asks
    raster.depthClampEnable = VK_FALSE;
    raster.lineWidth = 1.0f;
    VkPipelineDepthStencilStateCreateInfo depth = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    depth.depthTestEnable = VK_TRUE;
    depth.depthWriteEnable = VK_TRUE;
    depth.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineMultisampleStateCreateInfo multisample = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendStateCreateInfo color_blend = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    const std::array<VkDynamicState, 3> dynamics = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_DEPTH_BIAS};
    VkPipelineDynamicStateCreateInfo     dynamic = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = static_cast<std::uint32_t>(dynamics.size());
    dynamic.pDynamicStates = dynamics.data();
    VkPipelineRenderingCreateInfo rendering = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.depthAttachmentFormat = kShadowFormat;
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
    info.layout = shadow_layout_;
    Check(vkCreateGraphicsPipelines(device_, cache_, 1, &info, nullptr, &shadow_), "vkCreateGraphicsPipelines");
    // Ambient occlusion's depth first: the same, from the screen's camera, nearer more as the screen's depth is, and nothing pushed back; with its
    // mask of characters beside it.
    raster.depthBiasEnable = VK_FALSE;
    depth.depthCompareOp = VK_COMPARE_OP_GREATER;
    occlusion_mask_module_ = Module(k_shadow_frag_mask, sizeof(k_shadow_frag_mask));
    stages[1].module = occlusion_mask_module_;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &kSceneFormat;
    VkPipelineColorBlendAttachmentState mask_blend = {};
    mask_blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    color_blend.attachmentCount = 1;
    color_blend.pAttachments = &mask_blend;
    Check(vkCreateGraphicsPipelines(device_, cache_, 1, &info, nullptr, &occlusion_depth_), "vkCreateGraphicsPipelines");

    // The ground grass grows from (ground_map.vert, ground_map.frag): the casters' vertices and albedo, the highest surface nearest, its colour beside.
    // The albedo, the layer above's depth for a layer peeled beneath it (kGroundPeel), and a path's map (kGroundPath).
    std::array<VkDescriptorSetLayoutBinding, 3> ground_bindings = {};
    for (std::uint32_t i = 0; i < ground_bindings.size(); i++) {
        ground_bindings[i].binding = i;
        ground_bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        ground_bindings[i].descriptorCount = 1;
        ground_bindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo ground_set = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    ground_set.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    ground_set.bindingCount = static_cast<std::uint32_t>(ground_bindings.size());
    ground_set.pBindings = ground_bindings.data();
    Check(vkCreateDescriptorSetLayout(device_, &ground_set, nullptr, &ground_map_set_layout_), "vkCreateDescriptorSetLayout");
    const VkPushConstantRange  ground_push = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(GroundMapConstants)};
    layout.pSetLayouts = &ground_map_set_layout_;
    layout.pPushConstantRanges = &ground_push;
    Check(vkCreatePipelineLayout(device_, &layout, nullptr, &ground_map_layout_), "vkCreatePipelineLayout");
    ground_map_vertex_module_ = Module(k_ground_map_vert, sizeof(k_ground_map_vert));
    ground_map_fragment_module_ = Module(k_ground_map_frag, sizeof(k_ground_map_frag));
    stages[0].module = ground_map_vertex_module_;
    stages[1].module = ground_map_fragment_module_;
    depth.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL; // ties to what's drawn later: the dirt laid over the grass
    rendering.pColorAttachmentFormats = &kGroundFormat;
    info.layout = ground_map_layout_;
    Check(vkCreateGraphicsPipelines(device_, cache_, 1, &info, nullptr, &ground_map_), "vkCreateGraphicsPipelines");

    // Compared as it's sampled, and filtered across the four nearest texels where the GPU can filter its depth: outside the map, lit.
    VkFormatProperties format = {};
    vkGetPhysicalDeviceFormatProperties(physical, kShadowFormat, &format);
    const VkFilter filter = (format.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0 ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    VkSamplerCreateInfo sampler = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampler.magFilter = filter;
    sampler.minFilter = filter;
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    sampler.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    sampler.compareEnable = VK_TRUE;
    sampler.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    Check(vkCreateSampler(device_, &sampler, nullptr, &shadow_sampler_), "vkCreateSampler");
}

VkSampler Pipelines::SamplerFor(const Material &material, int anisotropy, float mip_bias) {
    const int  samples = material.filter == Filter::Linear && anisotropy > 1 ? anisotropy : 0;
    const int  eighths = material.filter == Filter::Linear && std::isfinite(mip_bias) ? static_cast<int>(std::lround(std::clamp(mip_bias, -2.0f, 0.0f) * 8.0f)) : 0;
    const auto key = std::make_tuple(material.filter, material.wrap_u, material.wrap_v, samples, eighths);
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
    info.mipLodBias = static_cast<float>(eighths) / 8.0f;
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

VkPipeline Pipelines::MakeComposite(bool motion) const {
    std::array<VkPipelineShaderStageCreateInfo, 2> stages = {};
    stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = output_vertex_module_;
    stages[0].pName = "main";
    stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = motion ? interface_motion_module_ : interface_module_;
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
    // With motion: motion as the scene left it, and reactive raised to how much the interface covers.
    VkPipelineColorBlendAttachmentState keeps = {};
    VkPipelineColorBlendAttachmentState raises = {};
    raises.colorWriteMask = VK_COLOR_COMPONENT_R_BIT;
    raises.blendEnable = VK_TRUE;
    raises.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    raises.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
    raises.colorBlendOp = VK_BLEND_OP_MAX;
    raises.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    raises.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    raises.alphaBlendOp = VK_BLEND_OP_MAX;
    const std::array<VkPipelineColorBlendAttachmentState, 3> blends = {blend, keeps, raises};
    color_blend.attachmentCount = motion ? 3u : 1u;
    color_blend.pAttachments = blends.data();
    const std::array<VkDynamicState, 2> dynamics = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = static_cast<std::uint32_t>(dynamics.size());
    dynamic.pDynamicStates = dynamics.data();
    VkPipelineRenderingCreateInfo rendering = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    const std::array<VkFormat, 3> formats = {kSceneFormat, kMotionFormat, kReactiveFormat};
    rendering.colorAttachmentCount = motion ? 3u : 1u;
    rendering.pColorAttachmentFormats = formats.data();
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

// Over the finished screen, alone: the first draw's alpha is 1, so motion replaces the picture, and reactive goes over it by how much. The screen's alpha stays.
VkPipeline Pipelines::MakeFullFrame(VkShaderModule fragment, VkPipelineLayout layout, bool blended, VkFormat format, bool adds) const {
    std::array<VkPipelineShaderStageCreateInfo, 2> stages = {};
    stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = output_vertex_module_;
    stages[0].pName = "main";
    stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragment;
    stages[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo   input = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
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
    // Blended, over the picture by alpha (or added to it), leaving its alpha; otherwise replacing all of it.
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | (blended ? 0u : VK_COLOR_COMPONENT_A_BIT);
    blend.blendEnable = blended ? VK_TRUE : VK_FALSE;
    blend.srcColorBlendFactor = adds ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_SRC_ALPHA;
    blend.dstColorBlendFactor = adds ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.colorBlendOp = VK_BLEND_OP_ADD;
    VkPipelineColorBlendStateCreateInfo color_blend = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    color_blend.attachmentCount = 1;
    color_blend.pAttachments = &blend;
    const std::array<VkDynamicState, 2> dynamics = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo    dynamic = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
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
    info.layout = layout;
    VkPipeline pipeline = VK_NULL_HANDLE;
    Check(vkCreateGraphicsPipelines(device_, cache_, 1, &info, nullptr, &pipeline), "vkCreateGraphicsPipelines");
    return pipeline;
}

// Over the screen within the shadow volumes' mark (stencil not 0, as SetDrawState has the game's darkening), darkening what's there by its alpha, as
// Blend::Darken does, and leaving the screen's alpha.
VkPipeline Pipelines::MakeShadowFog() const {
    std::array<VkPipelineShaderStageCreateInfo, 2> stages = {};
    stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = output_vertex_module_;
    stages[0].pName = "main";
    stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = shadow_fog_module_;
    stages[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo   input = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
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
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    blend.blendEnable = VK_TRUE;
    blend.srcColorBlendFactor = VK_BLEND_FACTOR_ZERO;
    blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.colorBlendOp = VK_BLEND_OP_ADD;
    VkPipelineColorBlendStateCreateInfo color_blend = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    color_blend.attachmentCount = 1;
    color_blend.pAttachments = &blend;
    VkPipelineDepthStencilStateCreateInfo depth = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    depth.stencilTestEnable = VK_TRUE;
    depth.front = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_NOT_EQUAL, 0xFF, 0x00, 0};
    depth.back = depth.front;
    const std::array<VkDynamicState, 2> dynamics = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo    dynamic = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = static_cast<std::uint32_t>(dynamics.size());
    dynamic.pDynamicStates = dynamics.data();
    const VkFormat                format = kSceneFormat;
    VkPipelineRenderingCreateInfo rendering = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &format;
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
    info.layout = full_frame_layout_;
    VkPipeline pipeline = VK_NULL_HANDLE;
    Check(vkCreateGraphicsPipelines(device_, cache_, 1, &info, nullptr, &pipeline), "vkCreateGraphicsPipelines");
    return pipeline;
}

VkPipeline Pipelines::MakeDepthCopy() const {
    std::array<VkPipelineShaderStageCreateInfo, 2> stages = {};
    stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = output_vertex_module_;
    stages[0].pName = "main";
    stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = depth_copy_module_;
    stages[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo   input = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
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
    VkPipelineColorBlendStateCreateInfo   color_blend = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    VkPipelineDepthStencilStateCreateInfo depth = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    depth.depthTestEnable = VK_TRUE;
    depth.depthWriteEnable = VK_TRUE;
    depth.depthCompareOp = VK_COMPARE_OP_ALWAYS;
    const std::array<VkDynamicState, 2> dynamics = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo    dynamic = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = static_cast<std::uint32_t>(dynamics.size());
    dynamic.pDynamicStates = dynamics.data();
    VkPipelineRenderingCreateInfo rendering = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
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
    info.layout = full_frame_layout_;
    VkPipeline pipeline = VK_NULL_HANDLE;
    Check(vkCreateGraphicsPipelines(device_, cache_, 1, &info, nullptr, &pipeline), "vkCreateGraphicsPipelines");
    return pipeline;
}

bool Pipelines::InterfaceHolds(Blend blend) {
    return blend == Blend::Opaque || blend == Blend::Alpha || blend == Blend::Additive || blend == Blend::AddFixed;
}

VkPipeline Pipelines::For(const Material &material, bool lines, bool mesh, bool interface, MotionRole motion, bool refracts, bool pulled, bool projects,
                          Prepass prepass) {
    const PipelineKey key = {material.blend, material.writes_color, lines, mesh, interface, motion, refracts, pulled, projects, prepass};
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
    const auto [blend_mode, writes_color, lines, mesh, interface, motion, refracts, pulled, projects, prepass] = key;
    const bool moving = motion != MotionRole::None;
    std::array<VkPipelineShaderStageCreateInfo, 2> stages = {};
    stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = pulled ? (moving ? mesh_pulled_motion_module_ : mesh_pulled_module_)
                       : mesh ? (moving ? mesh_motion_module_ : mesh_module_)
                              : (moving ? vertex_motion_module_ : vertex_module_);
    stages[0].pName = "main";
    stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = !mesh                       ? (moving ? fragment_motion_module_ : fragment_module_)
                       : prepass == Prepass::Depth  ? mesh_fragment_depth_module_
                       : prepass == Prepass::Colour ? (moving ? mesh_fragment_early_motion_module_ : mesh_fragment_early_module_)
                       : projects                   ? mesh_fragment_project_module_
                       : refracts                   ? mesh_fragment_refract_module_
                       : moving                     ? mesh_fragment_motion_module_
                                                    : mesh_fragment_module_;
    stages[1].pName = "main";
    // A draw writing motion has a second stream, where the frame before drew each vertex: its own vertices again for one that stands still (strides
    // are given with each draw, since an immediate mesh's come packed).
    const bool                                     previous = moving;
    const std::array<VkVertexInputBindingDescription, 2> bindings = {
        {{0, static_cast<std::uint32_t>(mesh ? sizeof(GpuVertex3D) : sizeof(GpuVertex)), VK_VERTEX_INPUT_RATE_VERTEX}, {1, sizeof(GpuVertex3D), VK_VERTEX_INPUT_RATE_VERTEX}}};
    // The stream of the frame before last, so it can be left out; a mesh's baked occlusion (location 5) before it.
    const std::array<VkVertexInputAttributeDescription, 6> attributes =
        mesh ? std::array<VkVertexInputAttributeDescription, 6>{{{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(GpuVertex3D, px)},
                                                                 {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(GpuVertex3D, nx)},
                                                                 {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(GpuVertex3D, u)},
                                                                 {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(GpuVertex3D, r)},
                                                                 {5, 0, VK_FORMAT_R32_SFLOAT, offsetof(GpuVertex3D, occlusion)},
                                                                 {4, 1, VK_FORMAT_R32G32B32_SFLOAT, 0}}}
             : std::array<VkVertexInputAttributeDescription, 6>{{{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(GpuVertex, x)},
                                                                 {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(GpuVertex, u)},
                                                                 {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(GpuVertex, r)},
                                                                 {3, 0, VK_FORMAT_R32_SFLOAT, offsetof(GpuVertex, fog)},
                                                                 {4, 1, VK_FORMAT_R32G32B32_SFLOAT, offsetof(GpuVertex, x)}}};
    const std::uint32_t own = mesh ? 5u : 4u;
    VkPipelineVertexInputStateCreateInfo input = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    // Built from records, no streams at all.
    input.vertexBindingDescriptionCount = pulled ? 0u : previous ? 2u : 1u;
    input.pVertexBindingDescriptions = bindings.data();
    input.vertexAttributeDescriptionCount = pulled ? 0u : previous ? own + 1u : own;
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
    // Motion and reactive, by what the draw does to them: replaced, left alone, or reactive raised (by maximum) to what it covers.
    VkPipelineColorBlendAttachmentState motion_blend = {};
    VkPipelineColorBlendAttachmentState reactive_blend = {};
    if (motion == MotionRole::Writes && writes_color) {
        motion_blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT;
        reactive_blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT;
    } else if (motion == MotionRole::Reactive && writes_color) {
        // Motion is written where the draw is solid, its alpha saying so (draw2d.frag), and kept elsewhere.
        motion_blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT;
        motion_blend.blendEnable = VK_TRUE;
        motion_blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        motion_blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        motion_blend.colorBlendOp = VK_BLEND_OP_ADD;
        motion_blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        motion_blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        motion_blend.alphaBlendOp = VK_BLEND_OP_ADD;
        reactive_blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT;
        reactive_blend.blendEnable = VK_TRUE;
        reactive_blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        reactive_blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        reactive_blend.colorBlendOp = VK_BLEND_OP_MAX;
        reactive_blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        reactive_blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        reactive_blend.alphaBlendOp = VK_BLEND_OP_MAX;
    }
    const std::array<VkPipelineColorBlendAttachmentState, 3> blends = {blend, motion_blend, reactive_blend};
    VkPipelineColorBlendStateCreateInfo                    color_blend = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    color_blend.attachmentCount = moving ? 3u : 1u;
    color_blend.pAttachments = blends.data();
    std::vector<VkDynamicState> dynamics = {VK_DYNAMIC_STATE_VIEWPORT,           VK_DYNAMIC_STATE_SCISSOR,           VK_DYNAMIC_STATE_BLEND_CONSTANTS,
                                            VK_DYNAMIC_STATE_CULL_MODE,          VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE, VK_DYNAMIC_STATE_DEPTH_COMPARE_OP,
                                            VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE, VK_DYNAMIC_STATE_STENCIL_OP,        VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,
                                            VK_DYNAMIC_STATE_STENCIL_WRITE_MASK, VK_DYNAMIC_STATE_STENCIL_REFERENCE};
    if (previous) {
        dynamics.push_back(VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE);
    }
    if (lines) {
        dynamics.push_back(VK_DYNAMIC_STATE_LINE_WIDTH); // as wide as the render scale: see VulkanRenderer's Record2D
    }
    VkPipelineDynamicStateCreateInfo dynamic = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = static_cast<std::uint32_t>(dynamics.size());
    dynamic.pDynamicStates = dynamics.data();
    VkPipelineRenderingCreateInfo rendering = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    const std::array<VkFormat, 3> formats = {kSceneFormat, kMotionFormat, kReactiveFormat};
    rendering.colorAttachmentCount = moving ? 3u : 1u;
    rendering.pColorAttachmentFormats = formats.data();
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
                    keys.emplace_back(static_cast<Blend>(blend), writes_color, lines, mesh, false, MotionRole::None, false, false, false, Prepass::None);
                    for (const MotionRole role : {MotionRole::Writes, MotionRole::Keeps, MotionRole::Reactive}) {
                        if (motion_) {
                            keys.emplace_back(static_cast<Blend>(blend), writes_color, lines, mesh, false, role, false, false, false, Prepass::None); // the screen's
                        }
                    }
                    if (mesh && writes_color && !lines) {
                        keys.emplace_back(static_cast<Blend>(blend), true, false, true, false, MotionRole::None, true, false, false, Prepass::None); // water's
                    }
                    if (mesh && writes_color && !lines && static_cast<Blend>(blend) == Blend::Alpha) {
                        keys.emplace_back(Blend::Alpha, true, false, true, false, MotionRole::None, false, false, true, Prepass::None); // a path's laid onto the ground
                    }
                }
                if (InterfaceHolds(static_cast<Blend>(blend))) {
                    keys.emplace_back(static_cast<Blend>(blend), writes_color, lines, false, true, MotionRole::None, false, false, false, Prepass::None);
                    if (!lines) {
                        keys.emplace_back(static_cast<Blend>(blend), writes_color, false, true, true, MotionRole::None, false, false, false, Prepass::None); // the interface's own 3D
                    }
                }
            }
        }
    }
    // Ground grass's thin blades: solid, onto the screen.
    keys.emplace_back(Blend::Opaque, true, false, true, false, MotionRole::None, false, true, false, Prepass::None);
    for (const MotionRole role : {MotionRole::Writes, MotionRole::Keeps, MotionRole::Reactive}) {
        if (motion_) {
            keys.emplace_back(Blend::Opaque, true, false, true, false, role, false, true, false, Prepass::None);
        }
    }
    // Foliage's depth pre-pass and its colour after it (cut-outs: opaque, tested), with and without motion.
    for (const MotionRole role : {MotionRole::None, MotionRole::Writes}) {
        if (role == MotionRole::None || motion_) {
            keys.emplace_back(Blend::Opaque, false, false, true, false, role, false, false, false, Prepass::Depth);
            keys.emplace_back(Blend::Opaque, true, false, true, false, role, false, false, false, Prepass::Colour);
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
