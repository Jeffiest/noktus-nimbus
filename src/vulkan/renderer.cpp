// Instance creation, device choice and swapchain setup derive from Kazarov's gfx/renderer.cpp and gfx/requirements.cpp, by
// TheMoonPeople, under the MIT licence: see CREDITS.md.

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <map>
#include <stdexcept>
#include <tuple>
#include <unordered_map>
#include <vector>

#include "draw2d_frag.h"
#include "draw2d_vert.h"
#include "noktus/vulkan_renderer.hpp"

namespace noktus {

namespace {

constexpr std::uint32_t kFramesInFlight = 2;
constexpr float         kFrameWidth = 640.0f; // the 4:3 space 2D is laid out in
constexpr float         kFrameHeight = 480.0f;
constexpr VkDeviceSize  kVertexBytes = 16u << 20;
constexpr VkFormat      kColorFormat = VK_FORMAT_R8G8B8A8_UNORM;

// What 2D's shaders take: position in clip space, uv normalised.
struct GpuVertex {
    float x, y, u, v, r, g, b, a, fog;
};

struct SurfaceConstants {
    float         fog_color[4];
    float         missing_alpha;
    float         alpha_reference;
    std::uint32_t flags;
    std::uint32_t alpha_test;
};

constexpr std::uint32_t kTextured = 1;
constexpr std::uint32_t kNoTextureAlpha = 2;
constexpr std::uint32_t kBlackIsClear = 4;
constexpr std::uint32_t kFog = 8;

struct Buffer {
    VkBuffer       buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void          *mapped = nullptr;
};

struct Image {
    VkImage        image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView    view = VK_NULL_HANDLE;
    std::uint32_t  width = 0;
    std::uint32_t  height = 0;
    std::uint32_t  levels = 1;
    bool           has_alpha = true;
};

void Check(VkResult result, const char *call) {
    if (result != VK_SUCCESS) {
        throw std::runtime_error(std::format("{} failed: {}", call, static_cast<int>(result)));
    }
}

bool HasExtension(VkPhysicalDevice device, const char *name) {
    std::uint32_t count = 0;
    vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> extensions(count);
    vkEnumerateDeviceExtensionProperties(device, nullptr, &count, extensions.data());
    return std::ranges::any_of(extensions, [&](const VkExtensionProperties &extension) { return std::strcmp(extension.extensionName, name) == 0; });
}

bool InstanceHasExtension(const char *name) {
    std::uint32_t count = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> extensions(count);
    vkEnumerateInstanceExtensionProperties(nullptr, &count, extensions.data());
    return std::ranges::any_of(extensions, [&](const VkExtensionProperties &extension) { return std::strcmp(extension.extensionName, name) == 0; });
}

class VulkanRenderer final : public Renderer {
public:
    explicit VulkanRenderer(const VulkanHost &host) : host_(host) {
        CreateInstance();
        if (host_.create_surface) {
            void *surface = nullptr;
            if (!host_.create_surface(instance_, &surface)) {
                throw std::runtime_error("the host could not make a surface");
            }
            surface_ = static_cast<VkSurfaceKHR>(surface);
        }
        PickDevice();
        CreateDevice();
        CreateFrames();
        if (surface_ != VK_NULL_HANDLE) {
            CreateSwapchain();
        }
        host_.pixel_size(&target_width_, &target_height_);
        CreateTarget();
        CreateDrawing();
    }

    ~VulkanRenderer() override {
        if (device_ != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(device_);
            DestroyDrawing();
            DestroySwapchain();
            if (swapchain_ != VK_NULL_HANDLE) {
                vkDestroySwapchainKHR(device_, swapchain_, nullptr);
            }
            for (Frame &frame : frames_) {
                for (Image &image : frame.retired) {
                    DestroyImage(image);
                }
                DestroyBuffer(frame.vertices);
                vkDestroyFence(device_, frame.done, nullptr);
                vkDestroySemaphore(device_, frame.acquired, nullptr);
            }
            vkDestroyCommandPool(device_, pool_, nullptr);
            vkDestroyDevice(device_, nullptr);
        }
        if (surface_ != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(instance_, surface_, nullptr);
        }
        if (instance_ != VK_NULL_HANDLE) {
            vkDestroyInstance(instance_, nullptr);
        }
    }

    const std::string &DeviceName() const { return device_name_; }

    TextureId CreateTexture(const TextureDesc &desc) override {
        Image image = MakeImage(desc.width, desc.height, desc.levels, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        image.has_alpha = desc.has_alpha;
        const auto id = static_cast<TextureId>(++next_texture_);
        OneShot([&](VkCommandBuffer commands) {
            Barrier(commands, image.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT, image.levels);
        });
        textures_[id] = image;
        return id;
    }

    void UpdateTexture(TextureId texture, std::uint32_t level, const TexelRect &rect, std::span<const std::uint8_t> pixels) override {
        const auto found = textures_.find(texture);
        if (found == textures_.end() || pixels.empty()) {
            return;
        }
        Buffer staging = MakeBuffer(pixels.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        std::memcpy(staging.mapped, pixels.data(), pixels.size());
        const Image &image = found->second;
        OneShot([&](VkCommandBuffer commands) {
            Barrier(commands, image.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                    VK_ACCESS_2_TRANSFER_WRITE_BIT, image.levels);
            VkBufferImageCopy copy = {};
            copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
            copy.imageOffset = {static_cast<std::int32_t>(rect.x), static_cast<std::int32_t>(rect.y), 0};
            copy.imageExtent = {rect.width, rect.height, 1};
            vkCmdCopyBufferToImage(commands, staging.buffer, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
            Barrier(commands, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_2_SHADER_READ_BIT, image.levels);
        });
        DestroyBuffer(staging);
    }

    void CopyTexture(TextureId, const TexelRect &, TextureId, std::uint32_t, std::uint32_t) override {}

    void DestroyTexture(TextureId texture) override {
        const auto found = textures_.find(texture);
        if (found != textures_.end()) {
            // The tick being recorded may already draw with it, so it lives until the GPU is done with this frame.
            frames_[frame_index_].retired.push_back(found->second);
            textures_.erase(found);
        }
    }

    MeshId CreateMesh(std::span<const Vertex3D>, std::span<const std::uint32_t>) override { return MeshId::None; }
    void   UpdateMesh(MeshId, std::uint32_t, std::span<const Vertex3D>) override {}
    void   DestroyMesh(MeshId) override {}

    SurfaceId Surface(const SurfaceDesc &) override { return SurfaceId::None; }
    void      DrawTo(SurfaceId) override {}
    void      GrabScreen(SurfaceId) override {}

    void SetCamera(const Camera &) override {}
    void SetPass(Pass) override {}
    void Draw(const MeshDraw &) override {}
    void Draw(const Draw2D &draw) override { Record2D(draw); }
    void Draw(std::span<const Vertex3D>, std::span<const std::uint32_t>, const MeshDraw &) override {}

    void BeginTick() override {
        Frame &frame = frames_[frame_index_];
        Check(vkWaitForFences(device_, 1, &frame.done, VK_TRUE, UINT64_MAX), "vkWaitForFences");
        for (Image &image : frame.retired) {
            DestroyImage(image);
        }
        frame.retired.clear();
        if (swapchain_ != VK_NULL_HANDLE) {
            VkResult result = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX, frame.acquired, VK_NULL_HANDLE, &image_index_);
            if (result == VK_ERROR_OUT_OF_DATE_KHR) {
                CreateSwapchain();
                result = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX, frame.acquired, VK_NULL_HANDLE, &image_index_);
            }
            if (result != VK_SUBOPTIMAL_KHR) {
                Check(result, "vkAcquireNextImageKHR");
            }
        }
        Check(vkResetFences(device_, 1, &frame.done), "vkResetFences");
        Check(vkResetCommandBuffer(frame.commands, 0), "vkResetCommandBuffer");
        VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        Check(vkBeginCommandBuffer(frame.commands, &begin), "vkBeginCommandBuffer");
        vertex_used_ = 0;

        Barrier(frame.commands, target_.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT);
        VkRenderingAttachmentInfo color = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        color.imageView = target_.view;
        color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        color.clearValue.color = {{host_.clear_color.r, host_.clear_color.g, host_.clear_color.b, host_.clear_color.a}};
        VkRenderingInfo rendering = {VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea.extent = {target_width_, target_height_};
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &color;
        vkCmdBeginRendering(frame.commands, &rendering);
        VkViewport viewport = {0.0f, 0.0f, static_cast<float>(target_width_), static_cast<float>(target_height_), 0.0f, 1.0f};
        vkCmdSetViewport(frame.commands, 0, 1, &viewport);
    }

    void EndTick() override {
        Frame &frame = frames_[frame_index_];
        vkCmdEndRendering(frame.commands);
        Barrier(frame.commands, target_.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                VK_ACCESS_2_TRANSFER_READ_BIT);
        if (swapchain_ != VK_NULL_HANDLE) {
            Barrier(frame.commands, images_[image_index_], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, 0, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
            VkImageBlit blit = {};
            blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            blit.srcOffsets[1] = {static_cast<std::int32_t>(target_width_), static_cast<std::int32_t>(target_height_), 1};
            blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            blit.dstOffsets[1] = {static_cast<std::int32_t>(extent_.width), static_cast<std::int32_t>(extent_.height), 1};
            vkCmdBlitImage(frame.commands, target_.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, images_[image_index_],
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
            Barrier(frame.commands, images_[image_index_], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, 0);
        }
        Check(vkEndCommandBuffer(frame.commands), "vkEndCommandBuffer");

        VkSemaphoreSubmitInfo wait = {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        wait.semaphore = frame.acquired;
        wait.stageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        VkSemaphoreSubmitInfo signal = {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        VkCommandBufferSubmitInfo commands = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
        commands.commandBuffer = frame.commands;
        VkSubmitInfo2 submit = {VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
        submit.commandBufferInfoCount = 1;
        submit.pCommandBufferInfos = &commands;
        if (swapchain_ != VK_NULL_HANDLE) {
            signal.semaphore = rendered_[image_index_];
            signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            submit.waitSemaphoreInfoCount = 1;
            submit.pWaitSemaphoreInfos = &wait;
            submit.signalSemaphoreInfoCount = 1;
            submit.pSignalSemaphoreInfos = &signal;
        }
        Check(vkQueueSubmit2(queue_, 1, &submit, frame.done), "vkQueueSubmit2");

        if (swapchain_ != VK_NULL_HANDLE) {
            VkPresentInfoKHR present = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
            present.waitSemaphoreCount = 1;
            present.pWaitSemaphores = &rendered_[image_index_];
            present.swapchainCount = 1;
            present.pSwapchains = &swapchain_;
            present.pImageIndices = &image_index_;
            const VkResult result = vkQueuePresentKHR(queue_, &present);
            if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) {
                CreateSwapchain();
            } else {
                Check(result, "vkQueuePresentKHR");
            }
        }
        frame_index_ = (frame_index_ + 1) % kFramesInFlight;
    }

    std::vector<std::uint8_t> Read(std::uint32_t *width, std::uint32_t *height) {
        vkDeviceWaitIdle(device_);
        const VkDeviceSize bytes = static_cast<VkDeviceSize>(target_width_) * target_height_ * 4;
        Buffer             readback = MakeBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        OneShot([&](VkCommandBuffer commands) {
            VkBufferImageCopy copy = {};
            copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.imageExtent = {target_width_, target_height_, 1};
            vkCmdCopyImageToBuffer(commands, target_.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &copy);
        });
        const auto *data = static_cast<const std::uint8_t *>(readback.mapped);
        std::vector<std::uint8_t> pixels(data, data + bytes);
        DestroyBuffer(readback);
        *width = target_width_;
        *height = target_height_;
        return pixels;
    }

private:
    struct Frame {
        VkCommandBuffer commands = VK_NULL_HANDLE;
        VkFence         done = VK_NULL_HANDLE;
        VkSemaphore     acquired = VK_NULL_HANDLE;
        Buffer          vertices;
        std::vector<Image> retired;
    };

    std::uint32_t MemoryType(std::uint32_t allowed, VkMemoryPropertyFlags wanted) const {
        VkPhysicalDeviceMemoryProperties memory;
        vkGetPhysicalDeviceMemoryProperties(physical_, &memory);
        for (std::uint32_t i = 0; i < memory.memoryTypeCount; i++) {
            if ((allowed & (1u << i)) != 0 && (memory.memoryTypes[i].propertyFlags & wanted) == wanted) {
                return i;
            }
        }
        throw std::runtime_error("no suitable GPU memory");
    }

    Buffer MakeBuffer(VkDeviceSize size, VkBufferUsageFlags usage) const {
        Buffer             buffer;
        VkBufferCreateInfo info = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = size;
        info.usage = usage;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        Check(vkCreateBuffer(device_, &info, nullptr, &buffer.buffer), "vkCreateBuffer");
        VkMemoryRequirements needs;
        vkGetBufferMemoryRequirements(device_, buffer.buffer, &needs);
        VkMemoryAllocateInfo allocate = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocate.allocationSize = needs.size;
        allocate.memoryTypeIndex = MemoryType(needs.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        Check(vkAllocateMemory(device_, &allocate, nullptr, &buffer.memory), "vkAllocateMemory");
        Check(vkBindBufferMemory(device_, buffer.buffer, buffer.memory, 0), "vkBindBufferMemory");
        Check(vkMapMemory(device_, buffer.memory, 0, VK_WHOLE_SIZE, 0, &buffer.mapped), "vkMapMemory");
        return buffer;
    }

    void DestroyBuffer(Buffer &buffer) const {
        vkDestroyBuffer(device_, buffer.buffer, nullptr);
        vkFreeMemory(device_, buffer.memory, nullptr);
        buffer = {};
    }

    Image MakeImage(std::uint32_t width, std::uint32_t height, std::uint32_t levels, VkImageUsageFlags usage) const {
        Image image;
        image.width = width;
        image.height = height;
        image.levels = levels;
        VkImageCreateInfo info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = kColorFormat;
        info.extent = {width, height, 1};
        info.mipLevels = levels;
        info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = usage;
        Check(vkCreateImage(device_, &info, nullptr, &image.image), "vkCreateImage");
        VkMemoryRequirements needs;
        vkGetImageMemoryRequirements(device_, image.image, &needs);
        VkMemoryAllocateInfo allocate = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocate.allocationSize = needs.size;
        allocate.memoryTypeIndex = MemoryType(needs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        Check(vkAllocateMemory(device_, &allocate, nullptr, &image.memory), "vkAllocateMemory");
        Check(vkBindImageMemory(device_, image.image, image.memory, 0), "vkBindImageMemory");
        VkImageViewCreateInfo view = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image = image.image;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = kColorFormat;
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1};
        Check(vkCreateImageView(device_, &view, nullptr, &image.view), "vkCreateImageView");
        return image;
    }

    void DestroyImage(Image &image) const {
        vkDestroyImageView(device_, image.view, nullptr);
        vkDestroyImage(device_, image.image, nullptr);
        vkFreeMemory(device_, image.memory, nullptr);
        image = {};
    }

    template <typename Record>
    void OneShot(Record record) {
        VkCommandBufferAllocateInfo allocate = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocate.commandPool = pool_;
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = 1;
        VkCommandBuffer commands = VK_NULL_HANDLE;
        Check(vkAllocateCommandBuffers(device_, &allocate, &commands), "vkAllocateCommandBuffers");
        VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        Check(vkBeginCommandBuffer(commands, &begin), "vkBeginCommandBuffer");
        record(commands);
        Check(vkEndCommandBuffer(commands), "vkEndCommandBuffer");
        VkSubmitInfo submit = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &commands;
        Check(vkQueueSubmit(queue_, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit");
        Check(vkQueueWaitIdle(queue_), "vkQueueWaitIdle");
        vkFreeCommandBuffers(device_, pool_, 1, &commands);
    }

    void CreateTarget() {
        target_ = MakeImage(target_width_, target_height_, 1,
                            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    }

    VkShaderModule Module(const std::uint32_t *code, std::size_t bytes) const {
        VkShaderModuleCreateInfo info = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        info.codeSize = bytes;
        info.pCode = code;
        VkShaderModule module = VK_NULL_HANDLE;
        Check(vkCreateShaderModule(device_, &info, nullptr, &module), "vkCreateShaderModule");
        return module;
    }

    void CreateDrawing() {
        for (Frame &frame : frames_) {
            frame.vertices = MakeBuffer(kVertexBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        }
        vertex_module_ = Module(k_draw2d_vert, sizeof(k_draw2d_vert));
        fragment_module_ = Module(k_draw2d_frag, sizeof(k_draw2d_frag));

        VkDescriptorSetLayoutBinding binding = {};
        binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        binding.descriptorCount = 1;
        binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        VkDescriptorSetLayoutCreateInfo layout = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        layout.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
        layout.bindingCount = 1;
        layout.pBindings = &binding;
        Check(vkCreateDescriptorSetLayout(device_, &layout, nullptr, &set_layout_), "vkCreateDescriptorSetLayout");
        VkPushConstantRange push = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(SurfaceConstants)};
        VkPipelineLayoutCreateInfo pipeline = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pipeline.setLayoutCount = 1;
        pipeline.pSetLayouts = &set_layout_;
        pipeline.pushConstantRangeCount = 1;
        pipeline.pPushConstantRanges = &push;
        Check(vkCreatePipelineLayout(device_, &pipeline, nullptr, &pipeline_layout_), "vkCreatePipelineLayout");
        push_descriptors_ = reinterpret_cast<PFN_vkCmdPushDescriptorSetKHR>(vkGetDeviceProcAddr(device_, "vkCmdPushDescriptorSetKHR"));

        // Draws without a texture still bind one.
        white_ = CreateTexture({.name = "white", .width = 1, .height = 1});
        const std::array<std::uint8_t, 4> white = {255, 255, 255, 255};
        UpdateTexture(white_, 0, {0, 0, 1, 1}, white);
    }

    void DestroyDrawing() {
        for (auto &[key, pipeline] : pipelines_) {
            vkDestroyPipeline(device_, pipeline, nullptr);
        }
        for (auto &[key, sampler] : samplers_) {
            vkDestroySampler(device_, sampler, nullptr);
        }
        for (auto &[id, image] : textures_) {
            DestroyImage(image);
        }
        DestroyImage(target_);
        vkDestroyPipelineLayout(device_, pipeline_layout_, nullptr);
        vkDestroyDescriptorSetLayout(device_, set_layout_, nullptr);
        vkDestroyShaderModule(device_, vertex_module_, nullptr);
        vkDestroyShaderModule(device_, fragment_module_, nullptr);
    }

    VkSampler SamplerFor(const Material &material) {
        const auto key = std::make_tuple(material.filter, material.wrap_u, material.wrap_v);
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
        VkSampler sampler = VK_NULL_HANDLE;
        Check(vkCreateSampler(device_, &info, nullptr, &sampler), "vkCreateSampler");
        samplers_[key] = sampler;
        return sampler;
    }

    VkPipeline PipelineFor(const Material &material, bool lines) {
        const auto key = std::make_tuple(material.blend, material.writes_color, lines);
        const auto found = pipelines_.find(key);
        if (found != pipelines_.end()) {
            return found->second;
        }
        std::array<VkPipelineShaderStageCreateInfo, 2> stages = {};
        stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vertex_module_;
        stages[0].pName = "main";
        stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = fragment_module_;
        stages[1].pName = "main";
        VkVertexInputBindingDescription binding = {0, sizeof(GpuVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        const std::array<VkVertexInputAttributeDescription, 4> attributes = {{{0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(GpuVertex, x)},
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
        raster.cullMode = VK_CULL_MODE_NONE;
        raster.lineWidth = 1.0f;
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
        rendering.pColorAttachmentFormats = &kColorFormat;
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
        pipelines_[key] = pipeline;
        return pipeline;
    }

    // The window's pixels for a point of the 4:3 frame, as the frame sits centred at the window's height.
    float Scale() const { return std::min(static_cast<float>(target_height_) / kFrameHeight, static_cast<float>(target_width_) / kFrameWidth); }
    float OffsetX() const { return (static_cast<float>(target_width_) - kFrameWidth * Scale()) * 0.5f; }
    float OffsetY() const { return (static_cast<float>(target_height_) - kFrameHeight * Scale()) * 0.5f; }

    // What a layer does to a rectangle of the frame: Window carries edges on the frame's edge out to the window's, Cover stretches.
    void PlaceQuad(std::array<Vertex2D, 4> &quad, Layer2D layer) const {
        const float left = -OffsetX() / Scale();
        const float right = kFrameWidth + OffsetX() / Scale();
        const float top = -OffsetY() / Scale();
        const float bottom = kFrameHeight + OffsetY() / Scale();
        float low_x = quad[0].x, high_x = quad[0].x, low_y = quad[0].y, high_y = quad[0].y;
        for (const Vertex2D &vertex : quad) {
            low_x = std::min(low_x, vertex.x);
            high_x = std::max(high_x, vertex.x);
            low_y = std::min(low_y, vertex.y);
            high_y = std::max(high_y, vertex.y);
        }
        for (Vertex2D &vertex : quad) {
            if (layer == Layer2D::Cover) {
                vertex.x = left + (vertex.x - low_x) / (high_x - low_x) * (right - left);
                vertex.y = top + (vertex.y - low_y) / (high_y - low_y) * (bottom - top);
            } else if (layer == Layer2D::Window) {
                if (vertex.x == low_x && low_x <= 0.0f) {
                    vertex.x = std::min(vertex.x, left);
                }
                if (vertex.x == high_x && high_x >= kFrameWidth) {
                    vertex.x = std::max(vertex.x, right);
                }
                if (vertex.y == low_y && low_y <= 0.0f) {
                    vertex.y = std::min(vertex.y, top);
                }
                if (vertex.y == high_y && high_y >= kFrameHeight) {
                    vertex.y = std::max(vertex.y, bottom);
                }
            }
        }
    }

    GpuVertex ToGpu(const Vertex2D &vertex, float u_scale, float v_scale) const {
        const float x = vertex.x * Scale() + OffsetX();
        const float y = vertex.y * Scale() + OffsetY();
        return {x / static_cast<float>(target_width_) * 2.0f - 1.0f,
                y / static_cast<float>(target_height_) * 2.0f - 1.0f,
                vertex.u * u_scale,
                vertex.v * v_scale,
                vertex.color.r,
                vertex.color.g,
                vertex.color.b,
                vertex.color.a,
                vertex.fog};
    }

    void Record2D(const Draw2D &draw) {
        if (draw.vertices.empty()) {
            return;
        }
        Frame             &frame = frames_[frame_index_];
        const Material    &material = draw.material;
        const auto         found = textures_.find(material.albedo);
        const bool         textured = found != textures_.end();
        const Image       &image = textured ? found->second : textures_.at(white_);
        const float        u_scale = textured ? 1.0f / static_cast<float>(image.width) : 0.0f;
        const float        v_scale = textured ? 1.0f / static_cast<float>(image.height) : 0.0f;
        const bool         lines = draw.primitive == Primitive2D::Lines || draw.primitive == Primitive2D::LineStrip;
        std::vector<GpuVertex> out;
        out.reserve(draw.vertices.size() * 2);
        const auto add = [&](const Vertex2D &vertex) { out.push_back(ToGpu(vertex, u_scale, v_scale)); };
        const std::span<const Vertex2D> v = draw.vertices;
        switch (draw.primitive) {
            case Primitive2D::Triangles:
            case Primitive2D::Lines:
                for (const Vertex2D &vertex : v) {
                    add(vertex);
                }
                break;
            case Primitive2D::LineStrip:
                for (std::size_t i = 0; i + 1 < v.size(); i++) {
                    add(v[i]);
                    add(v[i + 1]);
                }
                break;
            case Primitive2D::TriangleFan:
                for (std::size_t i = 1; i + 1 < v.size(); i++) {
                    add(v[0]);
                    add(v[i]);
                    add(v[i + 1]);
                }
                break;
            case Primitive2D::TriangleStrip:
                if (v.size() == 4 && draw.layer != Layer2D::World && draw.layer != Layer2D::Ui) {
                    // A strip of four is a rectangle, with its corners in strip order.
                    std::array<Vertex2D, 4> quad = {v[0], v[1], v[3], v[2]};
                    PlaceQuad(quad, draw.layer);
                    add(quad[0]);
                    add(quad[1]);
                    add(quad[2]);
                    add(quad[0]);
                    add(quad[2]);
                    add(quad[3]);
                    break;
                }
                for (std::size_t i = 0; i + 2 < v.size(); i++) {
                    add(v[i]);
                    add(v[i + 1]);
                    add(v[i + 2]);
                }
                break;
            case Primitive2D::Quads:
                for (std::size_t i = 0; i + 3 < v.size(); i += 4) {
                    std::array<Vertex2D, 4> quad = {v[i], v[i + 1], v[i + 2], v[i + 3]};
                    PlaceQuad(quad, draw.layer);
                    add(quad[0]);
                    add(quad[1]);
                    add(quad[2]);
                    add(quad[0]);
                    add(quad[2]);
                    add(quad[3]);
                }
                break;
        }
        const VkDeviceSize bytes = out.size() * sizeof(GpuVertex);
        if (out.empty() || vertex_used_ + bytes > kVertexBytes) {
            return;
        }
        std::memcpy(static_cast<std::uint8_t *>(frame.vertices.mapped) + vertex_used_, out.data(), bytes);

        vkCmdBindPipeline(frame.commands, VK_PIPELINE_BIND_POINT_GRAPHICS, PipelineFor(material, lines));
        vkCmdBindVertexBuffers(frame.commands, 0, 1, &frame.vertices.buffer, &vertex_used_);
        vertex_used_ += bytes;

        VkRect2D scissor = {{0, 0}, {target_width_, target_height_}};
        if (material.clip && std::isfinite(material.clip->w) && std::isfinite(material.clip->h)) {
            const float x = material.clip->x * Scale() + OffsetX();
            const float y = material.clip->y * Scale() + OffsetY();
            const float right = x + material.clip->w * Scale();
            const float bottom = y + material.clip->h * Scale();
            // A clip that reaches the frame's edge reaches the window's.
            const bool to_left = material.clip->x <= 0.0f;
            const bool to_right = material.clip->x + material.clip->w >= kFrameWidth;
            const std::int32_t px = to_left ? 0 : static_cast<std::int32_t>(std::lround(x));
            const std::int32_t py = std::max(0, static_cast<std::int32_t>(std::lround(y)));
            const std::int32_t pr = to_right ? static_cast<std::int32_t>(target_width_) : static_cast<std::int32_t>(std::lround(right));
            const std::int32_t pb = std::min(static_cast<std::int32_t>(target_height_), static_cast<std::int32_t>(std::lround(bottom)));
            scissor = {{px, py}, {static_cast<std::uint32_t>(std::max(0, pr - px)), static_cast<std::uint32_t>(std::max(0, pb - py))}};
        }
        vkCmdSetScissor(frame.commands, 0, 1, &scissor);
        const float factor[4] = {material.blend_factor, material.blend_factor, material.blend_factor, material.blend_factor};
        vkCmdSetBlendConstants(frame.commands, factor);

        VkDescriptorImageInfo descriptor = {SamplerFor(material), image.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet  write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo = &descriptor;
        push_descriptors_(frame.commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_, 0, 1, &write);

        SurfaceConstants constants = {};
        constants.fog_color[0] = material.fog_color.r;
        constants.fog_color[1] = material.fog_color.g;
        constants.fog_color[2] = material.fog_color.b;
        constants.missing_alpha = material.missing_alpha;
        constants.alpha_reference = material.alpha_reference;
        constants.alpha_test = static_cast<std::uint32_t>(material.alpha_test);
        constants.flags = (textured ? kTextured : 0u) | (material.black_is_clear ? kBlackIsClear : 0u) | (material.fogged ? kFog : 0u) |
                          (textured && (!image.has_alpha || material.ignore_texture_alpha) ? kNoTextureAlpha : 0u);
        vkCmdPushConstants(frame.commands, pipeline_layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(constants), &constants);
        vkCmdDraw(frame.commands, static_cast<std::uint32_t>(out.size()), 1, 0, 0);
    }

    void CreateInstance() {
        std::uint32_t loader_version = VK_API_VERSION_1_0;
        vkEnumerateInstanceVersion(&loader_version);
        if (loader_version < VK_API_VERSION_1_3) {
            throw std::runtime_error("the Vulkan loader does not support Vulkan 1.3");
        }
        std::vector<const char *> extensions = host_.instance_extensions;
        // Drivers that implement Vulkan on another API (MoltenVK on Metal) only appear for an instance that asks for them.
        const bool portability = InstanceHasExtension(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
        if (portability) {
            extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
        }
        VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = host_.app_name.c_str();
        app.pEngineName = "Noktus Nimbus";
        app.apiVersion = VK_API_VERSION_1_3;
        VkInstanceCreateInfo info = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        info.flags = portability ? VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR : 0;
        info.pApplicationInfo = &app;
        info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
        info.ppEnabledExtensionNames = extensions.data();
        Check(vkCreateInstance(&info, nullptr, &instance_), "vkCreateInstance");
    }

    bool QueueThatPresents(VkPhysicalDevice device, std::uint32_t *family) const {
        std::uint32_t count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
        std::vector<VkQueueFamilyProperties> families(count);
        vkGetPhysicalDeviceQueueFamilyProperties(device, &count, families.data());
        for (std::uint32_t i = 0; i < count; i++) {
            VkBool32 present = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(device, i, surface_, &present);
            if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0 && present == VK_TRUE) {
                *family = i;
                return true;
            }
        }
        return false;
    }

    static bool AnyGraphicsQueue(VkPhysicalDevice device, std::uint32_t *family) {
        std::uint32_t count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
        std::vector<VkQueueFamilyProperties> families(count);
        vkGetPhysicalDeviceQueueFamilyProperties(device, &count, families.data());
        for (std::uint32_t i = 0; i < count; i++) {
            if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0) {
                *family = i;
                return true;
            }
        }
        return false;
    }

    void PickDevice() {
        std::uint32_t count = 0;
        vkEnumeratePhysicalDevices(instance_, &count, nullptr);
        std::vector<VkPhysicalDevice> devices(count);
        vkEnumeratePhysicalDevices(instance_, &count, devices.data());
        // The kind of GPU first: a software rasteriser is never picked over real hardware, and never at all unless it's alone.
        int best = -1;
        for (VkPhysicalDevice device : devices) {
            VkPhysicalDeviceProperties properties;
            vkGetPhysicalDeviceProperties(device, &properties);
            std::uint32_t family = 0;
            const bool usable = surface_ == VK_NULL_HANDLE ? AnyGraphicsQueue(device, &family)
                                                           : HasExtension(device, VK_KHR_SWAPCHAIN_EXTENSION_NAME) && QueueThatPresents(device, &family);
            if (properties.apiVersion < VK_API_VERSION_1_3 || !HasExtension(device, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME) || !usable) {
                continue;
            }
            const int score = properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU     ? 4
                              : properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2
                                                                                                : 0;
            if (score > best) {
                best = score;
                physical_ = device;
                queue_family_ = family;
                device_name_ = properties.deviceName;
            }
        }
        if (best < 0) {
            throw std::runtime_error("no Vulkan 1.3 device has what the renderer needs");
        }
    }

    void CreateDevice() {
        const float             priority = 1.0f;
        VkDeviceQueueCreateInfo queue = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        queue.queueFamilyIndex = queue_family_;
        queue.queueCount = 1;
        queue.pQueuePriorities = &priority;

        VkPhysicalDeviceVulkan13Features features13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        features13.dynamicRendering = VK_TRUE;
        features13.synchronization2 = VK_TRUE;

        std::vector<const char *> extensions = {VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME};
        if (surface_ != VK_NULL_HANDLE) {
            extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
        }
        // The spec requires enabling this wherever it's offered.
        if (HasExtension(physical_, "VK_KHR_portability_subset")) {
            extensions.push_back("VK_KHR_portability_subset");
        }
        VkDeviceCreateInfo info = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        info.pNext = &features13;
        info.queueCreateInfoCount = 1;
        info.pQueueCreateInfos = &queue;
        info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
        info.ppEnabledExtensionNames = extensions.data();
        Check(vkCreateDevice(physical_, &info, nullptr, &device_), "vkCreateDevice");
        vkGetDeviceQueue(device_, queue_family_, 0, &queue_);
    }

    void CreateFrames() {
        VkCommandPoolCreateInfo pool = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pool.queueFamilyIndex = queue_family_;
        Check(vkCreateCommandPool(device_, &pool, nullptr, &pool_), "vkCreateCommandPool");
        for (Frame &frame : frames_) {
            VkCommandBufferAllocateInfo allocate = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
            allocate.commandPool = pool_;
            allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            allocate.commandBufferCount = 1;
            Check(vkAllocateCommandBuffers(device_, &allocate, &frame.commands), "vkAllocateCommandBuffers");
            VkFenceCreateInfo fence = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
            fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
            Check(vkCreateFence(device_, &fence, nullptr, &frame.done), "vkCreateFence");
            VkSemaphoreCreateInfo semaphore = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            Check(vkCreateSemaphore(device_, &semaphore, nullptr, &frame.acquired), "vkCreateSemaphore");
        }
    }

    VkSurfaceFormatKHR PickFormat() const {
        std::uint32_t count = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface_, &count, nullptr);
        std::vector<VkSurfaceFormatKHR> formats(count);
        vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface_, &count, formats.data());
        for (const VkSurfaceFormatKHR &format : formats) {
            if ((format.format == VK_FORMAT_B8G8R8A8_UNORM || format.format == VK_FORMAT_R8G8B8A8_UNORM) &&
                format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                return format;
            }
        }
        return formats[0];
    }

    void DestroySwapchain() {
        for (VkImageView view : views_) {
            vkDestroyImageView(device_, view, nullptr);
        }
        for (VkSemaphore semaphore : rendered_) {
            vkDestroySemaphore(device_, semaphore, nullptr);
        }
        views_.clear();
        rendered_.clear();
    }

    void CreateSwapchain() {
        vkDeviceWaitIdle(device_);
        DestroySwapchain();
        VkSurfaceCapabilitiesKHR capabilities;
        Check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_, surface_, &capabilities), "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
        VkExtent2D extent = capabilities.currentExtent;
        if (extent.width == UINT32_MAX) {
            std::uint32_t width = 0;
            std::uint32_t height = 0;
            host_.pixel_size(&width, &height);
            extent.width = std::clamp(width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
            extent.height = std::clamp(height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height);
        }
        std::uint32_t image_count = capabilities.minImageCount + 1;
        if (capabilities.maxImageCount != 0) {
            image_count = std::min(image_count, capabilities.maxImageCount);
        }
        const VkSurfaceFormatKHR format = PickFormat();
        VkSwapchainCreateInfoKHR info = {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
        info.surface = surface_;
        info.minImageCount = image_count;
        info.imageFormat = format.format;
        info.imageColorSpace = format.colorSpace;
        info.imageExtent = extent;
        info.imageArrayLayers = 1;
        info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.preTransform = capabilities.currentTransform;
        info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        info.presentMode = VK_PRESENT_MODE_FIFO_KHR;
        info.clipped = VK_TRUE;
        const VkSwapchainKHR old = swapchain_;
        info.oldSwapchain = old;
        Check(vkCreateSwapchainKHR(device_, &info, nullptr, &swapchain_), "vkCreateSwapchainKHR");
        if (old != VK_NULL_HANDLE) {
            vkDestroySwapchainKHR(device_, old, nullptr);
        }
        extent_ = extent;
        std::uint32_t count = 0;
        vkGetSwapchainImagesKHR(device_, swapchain_, &count, nullptr);
        images_.resize(count);
        vkGetSwapchainImagesKHR(device_, swapchain_, &count, images_.data());
        views_.resize(count);
        rendered_.resize(count);
        for (std::uint32_t i = 0; i < count; i++) {
            VkImageViewCreateInfo view = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            view.image = images_[i];
            view.viewType = VK_IMAGE_VIEW_TYPE_2D;
            view.format = format.format;
            view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            Check(vkCreateImageView(device_, &view, nullptr, &views_[i]), "vkCreateImageView");
            VkSemaphoreCreateInfo semaphore = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            Check(vkCreateSemaphore(device_, &semaphore, nullptr, &rendered_[i]), "vkCreateSemaphore");
        }
    }

    static void Barrier(VkCommandBuffer commands, VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 src_stage,
                        VkAccessFlags2 src_access, VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access, std::uint32_t levels = 1) {
        VkImageMemoryBarrier2 barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        barrier.srcStageMask = src_stage;
        barrier.srcAccessMask = src_access;
        barrier.dstStageMask = dst_stage;
        barrier.dstAccessMask = dst_access;
        barrier.oldLayout = from;
        barrier.newLayout = to;
        barrier.image = image;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1};
        VkDependencyInfo dependency = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dependency.imageMemoryBarrierCount = 1;
        dependency.pImageMemoryBarriers = &barrier;
        vkCmdPipelineBarrier2(commands, &dependency);
    }

    VulkanHost                            host_;
    VkInstance                            instance_ = VK_NULL_HANDLE;
    VkSurfaceKHR                          surface_ = VK_NULL_HANDLE;
    VkPhysicalDevice                      physical_ = VK_NULL_HANDLE;
    std::uint32_t                         queue_family_ = 0;
    VkDevice                              device_ = VK_NULL_HANDLE;
    VkQueue                               queue_ = VK_NULL_HANDLE;
    VkCommandPool                         pool_ = VK_NULL_HANDLE;
    VkSwapchainKHR                        swapchain_ = VK_NULL_HANDLE;
    VkExtent2D                            extent_ = {};
    std::vector<VkImage>                  images_;
    std::vector<VkImageView>              views_;
    std::vector<VkSemaphore>              rendered_;
    std::array<Frame, kFramesInFlight>    frames_;
    std::uint32_t                         frame_index_ = 0;
    std::uint32_t                         image_index_ = 0;
    std::string                           device_name_;

    using PipelineKey = std::tuple<Blend, bool, bool>;
    using SamplerKey = std::tuple<Filter, Wrap, Wrap>;
    std::uint32_t                         target_width_ = 0;
    std::uint32_t                         target_height_ = 0;
    Image                                 target_;
    VkDeviceSize                          vertex_used_ = 0;
    VkShaderModule                        vertex_module_ = VK_NULL_HANDLE;
    VkShaderModule                        fragment_module_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout                 set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout                      pipeline_layout_ = VK_NULL_HANDLE;
    PFN_vkCmdPushDescriptorSetKHR         push_descriptors_ = nullptr;
    std::map<PipelineKey, VkPipeline>     pipelines_;
    std::map<SamplerKey, VkSampler>       samplers_;
    std::map<TextureId, Image>            textures_;
    std::uint32_t                         next_texture_ = 0;
    TextureId                             white_ = TextureId::None;
};

} // namespace

std::unique_ptr<Renderer> CreateVulkanRenderer(const VulkanHost &host) {
    return std::make_unique<VulkanRenderer>(host);
}

std::vector<std::uint8_t> ReadScreen(Renderer &renderer, std::uint32_t *width, std::uint32_t *height) {
    return static_cast<VulkanRenderer &>(renderer).Read(width, height);
}

std::string RendererDeviceName(const Renderer &renderer) {
    return static_cast<const VulkanRenderer &>(renderer).DeviceName();
}

} // namespace noktus
