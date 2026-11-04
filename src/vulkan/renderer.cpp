// Instance creation, device choice and swapchain setup derive from Kazarov's gfx/renderer.cpp and gfx/requirements.cpp, by
// TheMoonPeople, under the MIT licence: see CREDITS.md.

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <stdexcept>
#include <vector>

#include "noktus/vulkan_renderer.hpp"

namespace noktus {

namespace {

constexpr std::uint32_t kFramesInFlight = 2;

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
        void *surface = nullptr;
        if (!host_.create_surface || !host_.create_surface(instance_, &surface)) {
            throw std::runtime_error("the host could not make a surface");
        }
        surface_ = static_cast<VkSurfaceKHR>(surface);
        PickDevice();
        CreateDevice();
        CreateFrames();
        CreateSwapchain();
    }

    ~VulkanRenderer() override {
        if (device_ != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(device_);
            DestroySwapchain();
            vkDestroySwapchainKHR(device_, swapchain_, nullptr);
            for (Frame &frame : frames_) {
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

    TextureId CreateTexture(const TextureDesc &) override { return TextureId::None; }
    void      UpdateTexture(TextureId, std::uint32_t, const TexelRect &, std::span<const std::uint8_t>) override {}
    void      CopyTexture(TextureId, const TexelRect &, TextureId, std::uint32_t, std::uint32_t) override {}
    void      DestroyTexture(TextureId) override {}
    MeshId    CreateMesh(std::span<const Vertex3D>, std::span<const std::uint32_t>) override { return MeshId::None; }
    void      UpdateMesh(MeshId, std::uint32_t, std::span<const Vertex3D>) override {}
    void      DestroyMesh(MeshId) override {}

    SurfaceId Surface(const SurfaceDesc &) override { return SurfaceId::None; }
    void      DrawTo(SurfaceId) override {}
    void      GrabScreen(SurfaceId) override {}

    void SetCamera(const Camera &) override {}
    void SetPass(Pass) override {}
    void Draw(const MeshDraw &) override {}
    void Draw(const Draw2D &) override {}
    void Draw(std::span<const Vertex3D>, std::span<const std::uint32_t>, const MeshDraw &) override {}

    void BeginTick() override {
        Frame &frame = frames_[frame_index_];
        Check(vkWaitForFences(device_, 1, &frame.done, VK_TRUE, UINT64_MAX), "vkWaitForFences");
        VkResult result = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX, frame.acquired, VK_NULL_HANDLE, &image_index_);
        if (result == VK_ERROR_OUT_OF_DATE_KHR) {
            CreateSwapchain();
            result = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX, frame.acquired, VK_NULL_HANDLE, &image_index_);
        }
        if (result != VK_SUBOPTIMAL_KHR) {
            Check(result, "vkAcquireNextImageKHR");
        }
        Check(vkResetFences(device_, 1, &frame.done), "vkResetFences");
        Check(vkResetCommandBuffer(frame.commands, 0), "vkResetCommandBuffer");
        VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        Check(vkBeginCommandBuffer(frame.commands, &begin), "vkBeginCommandBuffer");

        Barrier(frame.commands, images_[image_index_], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        VkRenderingAttachmentInfo color = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        color.imageView = views_[image_index_];
        color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        color.clearValue.color = {{host_.clear_color.r, host_.clear_color.g, host_.clear_color.b, host_.clear_color.a}};
        VkRenderingInfo rendering = {VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea.extent = extent_;
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &color;
        vkCmdBeginRendering(frame.commands, &rendering);
    }

    void EndTick() override {
        Frame &frame = frames_[frame_index_];
        vkCmdEndRendering(frame.commands);
        Barrier(frame.commands, images_[image_index_], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, 0);
        Check(vkEndCommandBuffer(frame.commands), "vkEndCommandBuffer");

        VkSemaphoreSubmitInfo wait = {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        wait.semaphore = frame.acquired;
        wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSemaphoreSubmitInfo signal = {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        signal.semaphore = rendered_[image_index_];
        signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        VkCommandBufferSubmitInfo commands = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
        commands.commandBuffer = frame.commands;
        VkSubmitInfo2 submit = {VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
        submit.waitSemaphoreInfoCount = 1;
        submit.pWaitSemaphoreInfos = &wait;
        submit.commandBufferInfoCount = 1;
        submit.pCommandBufferInfos = &commands;
        submit.signalSemaphoreInfoCount = 1;
        submit.pSignalSemaphoreInfos = &signal;
        Check(vkQueueSubmit2(queue_, 1, &submit, frame.done), "vkQueueSubmit2");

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
        frame_index_ = (frame_index_ + 1) % kFramesInFlight;
    }

private:
    struct Frame {
        VkCommandBuffer commands = VK_NULL_HANDLE;
        VkFence         done = VK_NULL_HANDLE;
        VkSemaphore     acquired = VK_NULL_HANDLE;
    };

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
            if (properties.apiVersion < VK_API_VERSION_1_3 || !HasExtension(device, VK_KHR_SWAPCHAIN_EXTENSION_NAME) ||
                !QueueThatPresents(device, &family)) {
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
            throw std::runtime_error("no Vulkan 1.3 device can draw to the window");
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

        std::vector<const char *> extensions = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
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
        info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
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
                        VkAccessFlags2 src_access, VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access) {
        VkImageMemoryBarrier2 barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        barrier.srcStageMask = src_stage;
        barrier.srcAccessMask = src_access;
        barrier.dstStageMask = dst_stage;
        barrier.dstAccessMask = dst_access;
        barrier.oldLayout = from;
        barrier.newLayout = to;
        barrier.image = image;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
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
};

} // namespace

std::unique_ptr<Renderer> CreateVulkanRenderer(const VulkanHost &host) {
    return std::make_unique<VulkanRenderer>(host);
}

std::string RendererDeviceName(const Renderer &renderer) {
    return static_cast<const VulkanRenderer &>(renderer).DeviceName();
}

} // namespace noktus
