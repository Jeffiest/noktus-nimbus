// Instance creation, device choice and swapchain setup derive from Kazarov's gfx/renderer.cpp and gfx/requirements.cpp, by
// TheMoonPeople, under the MIT licence: see CREDITS.md.

#include "vulkan/gpu.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <stdexcept>

namespace noktus {

namespace {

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

} // namespace

void Check(VkResult result, const char *call) {
    if (result != VK_SUCCESS) {
        throw std::runtime_error(std::format("{} failed: {}", call, static_cast<int>(result)));
    }
}

void Barrier(VkCommandBuffer commands, VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 src_stage,
                    VkAccessFlags2 src_access, VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access, std::uint32_t levels, VkImageAspectFlags aspects) {
    VkImageMemoryBarrier2 barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    barrier.srcStageMask = src_stage;
    barrier.srcAccessMask = src_access;
    barrier.dstStageMask = dst_stage;
    barrier.dstAccessMask = dst_access;
    barrier.oldLayout = from;
    barrier.newLayout = to;
    barrier.image = image;
    barrier.subresourceRange = {aspects, 0, levels, 0, 1};
    VkDependencyInfo dependency = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(commands, &dependency);
}

Gpu::Gpu(const VulkanHost &host) : host_(host), present_mode_(host.present_mode) {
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
    VkCommandPoolCreateInfo pool = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool.queueFamilyIndex = queue_family_;
    Check(vkCreateCommandPool(device_, &pool, nullptr, &pool_), "vkCreateCommandPool");
    if (surface_ != VK_NULL_HANDLE) {
        CreateSwapchain();
    }
}

Gpu::~Gpu() {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
        DestroySwapchain();
        if (swapchain_ != VK_NULL_HANDLE) {
            vkDestroySwapchainKHR(device_, swapchain_, nullptr);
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

std::uint32_t Gpu::MemoryType(std::uint32_t allowed, VkMemoryPropertyFlags wanted) const {
    VkPhysicalDeviceMemoryProperties memory;
    vkGetPhysicalDeviceMemoryProperties(physical_, &memory);
    for (std::uint32_t i = 0; i < memory.memoryTypeCount; i++) {
        if ((allowed & (1u << i)) != 0 && (memory.memoryTypes[i].propertyFlags & wanted) == wanted) {
            return i;
        }
    }
    throw std::runtime_error("no suitable GPU memory");
}

VkDeviceMemory Gpu::BindMemory(VkImage image) const {
    VkMemoryRequirements needs;
    vkGetImageMemoryRequirements(device_, image, &needs);
    VkMemoryAllocateInfo allocate = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocate.allocationSize = needs.size;
    allocate.memoryTypeIndex = MemoryType(needs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VkDeviceMemory memory = VK_NULL_HANDLE;
    Check(vkAllocateMemory(device_, &allocate, nullptr, &memory), "vkAllocateMemory");
    Check(vkBindImageMemory(device_, image, memory, 0), "vkBindImageMemory");
    return memory;
}

Buffer Gpu::MakeBuffer(VkDeviceSize size, VkBufferUsageFlags usage) const {
    Buffer             buffer;
    VkBufferCreateInfo info = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = size;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    Check(vkCreateBuffer(device_, &info, nullptr, &buffer.buffer), "vkCreateBuffer");
    VkMemoryRequirements needs;
    vkGetBufferMemoryRequirements(device_, buffer.buffer, &needs);
    try {
        VkMemoryAllocateInfo allocate = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocate.allocationSize = needs.size;
        allocate.memoryTypeIndex = MemoryType(needs.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        VkDeviceMemory memory = VK_NULL_HANDLE; // a failed call leaves its output undefined
        Check(vkAllocateMemory(device_, &allocate, nullptr, &memory), "vkAllocateMemory");
        buffer.memory = memory;
        Check(vkBindBufferMemory(device_, buffer.buffer, buffer.memory, 0), "vkBindBufferMemory");
        Check(vkMapMemory(device_, buffer.memory, 0, VK_WHOLE_SIZE, 0, &buffer.mapped), "vkMapMemory");
    } catch (...) {
        DestroyBuffer(buffer);
        throw;
    }
    return buffer;
}

void Gpu::DestroyBuffer(Buffer &buffer) const {
    vkDestroyBuffer(device_, buffer.buffer, nullptr);
    vkFreeMemory(device_, buffer.memory, nullptr);
    buffer = {};
}

Image Gpu::MakeImage(std::uint32_t width, std::uint32_t height, std::uint32_t levels, VkImageUsageFlags usage) const {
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
    image.memory = BindMemory(image.image);
    VkImageViewCreateInfo view = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = image.image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = kColorFormat;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1};
    Check(vkCreateImageView(device_, &view, nullptr, &image.view), "vkCreateImageView");
    return image;
}

void Gpu::DestroyImage(Image &image) const {
    if (image.depth != VK_NULL_HANDLE) {
        vkDestroyImageView(device_, image.depth_view, nullptr);
        vkDestroyImage(device_, image.depth, nullptr);
        vkFreeMemory(device_, image.depth_memory, nullptr);
    }
    vkDestroyImageView(device_, image.view, nullptr);
    vkDestroyImage(device_, image.image, nullptr);
    vkFreeMemory(device_, image.memory, nullptr);
    image = {};
}

void Gpu::OneShot(const std::function<void(VkCommandBuffer)> &record) {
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

void Gpu::MakeDepth(std::uint32_t width, std::uint32_t height, VkImage *image, VkDeviceMemory *memory, VkImageView *view) const {
    VkImageCreateInfo info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = kDepthFormat;
    info.extent = {width, height, 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    Check(vkCreateImage(device_, &info, nullptr, image), "vkCreateImage");
    *memory = BindMemory(*image);
    VkImageViewCreateInfo depth_view = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    depth_view.image = *image;
    depth_view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    depth_view.format = kDepthFormat;
    depth_view.subresourceRange = {kDepthAspects, 0, 1, 0, 1};
    Check(vkCreateImageView(device_, &depth_view, nullptr, view), "vkCreateImageView");
}

void Gpu::CreateInstance() {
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

bool Gpu::QueueThatPresents(VkPhysicalDevice device, std::uint32_t *family) const {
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

bool Gpu::AnyGraphicsQueue(VkPhysicalDevice device, std::uint32_t *family) {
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

void Gpu::PickDevice() {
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
        VkFormatProperties depth;
        vkGetPhysicalDeviceFormatProperties(device, kDepthFormat, &depth);
        const bool has_depth = (depth.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0;
        if (properties.apiVersion < VK_API_VERSION_1_3 || !HasExtension(device, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME) || !usable || !has_depth) {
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
            largest_image_ = properties.limits.maxImageDimension2D;
            VkPhysicalDeviceFeatures features = {};
            vkGetPhysicalDeviceFeatures(device, &features);
            most_anisotropy_ = features.samplerAnisotropy == VK_TRUE ? static_cast<int>(properties.limits.maxSamplerAnisotropy) : 0;
            can_blit_depth_ = (depth.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT) != 0 && (depth.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT) != 0;
        }
    }
    if (best < 0) {
        throw std::runtime_error("no Vulkan 1.3 device has what the renderer needs");
    }
}

void Gpu::CreateDevice() {
    const float             priority = 1.0f;
    VkDeviceQueueCreateInfo queue = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queue.queueFamilyIndex = queue_family_;
    queue.queueCount = 1;
    queue.pQueuePriorities = &priority;

    VkPhysicalDeviceVulkan13Features features13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    features13.dynamicRendering = VK_TRUE;
    features13.synchronization2 = VK_TRUE;
    features13.shaderDemoteToHelperInvocation = VK_TRUE; // what a shader's discard compiles to

    std::vector<const char *> extensions = {VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME};
    if (surface_ != VK_NULL_HANDLE) {
        extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    }
    // Wanted, not needed: without it pacing falls back on the frames' own timing.
    VkPhysicalDevicePresentWaitFeaturesKHR present_wait = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR};
    VkPhysicalDevicePresentIdFeaturesKHR   present_id = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR};
    present_id.pNext = &present_wait;
    if (surface_ != VK_NULL_HANDLE && HasExtension(physical_, VK_KHR_PRESENT_ID_EXTENSION_NAME) && HasExtension(physical_, VK_KHR_PRESENT_WAIT_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 offered = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        offered.pNext = &present_id;
        vkGetPhysicalDeviceFeatures2(physical_, &offered);
    }
    const bool can_wait = present_id.presentId == VK_TRUE && present_wait.presentWait == VK_TRUE;
    if (can_wait) {
        extensions.push_back(VK_KHR_PRESENT_ID_EXTENSION_NAME);
        extensions.push_back(VK_KHR_PRESENT_WAIT_EXTENSION_NAME);
        present_wait.pNext = nullptr;
        features13.pNext = &present_id;
    }
    // The spec requires enabling this wherever it's offered.
    if (HasExtension(physical_, "VK_KHR_portability_subset")) {
        extensions.push_back("VK_KHR_portability_subset");
    }
    VkPhysicalDeviceFeatures features = {};
    features.samplerAnisotropy = most_anisotropy_ > 0 ? VK_TRUE : VK_FALSE;
    VkDeviceCreateInfo info = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    info.pNext = &features13;
    info.pEnabledFeatures = &features;
    info.queueCreateInfoCount = 1;
    info.pQueueCreateInfos = &queue;
    info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();
    Check(vkCreateDevice(physical_, &info, nullptr, &device_), "vkCreateDevice");
    vkGetDeviceQueue(device_, queue_family_, 0, &queue_);
    if (can_wait) {
        wait_for_present_ = reinterpret_cast<PFN_vkWaitForPresentKHR>(vkGetDeviceProcAddr(device_, "vkWaitForPresentKHR"));
    }
}

VkResult Gpu::WaitForPresent(std::uint64_t id, std::uint64_t timeout_nanoseconds) const {
    return wait_for_present_(device_, swapchain_, id, timeout_nanoseconds);
}

VkSurfaceFormatKHR Gpu::PickFormat() const {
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

void Gpu::DestroySwapchain() {
    for (VkSemaphore semaphore : rendered_) {
        vkDestroySemaphore(device_, semaphore, nullptr);
    }
    rendered_.clear();
}

VkPresentModeKHR Gpu::PickPresentMode() const {
    std::uint32_t count = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(physical_, surface_, &count, nullptr);
    std::vector<VkPresentModeKHR> modes(count);
    vkGetPhysicalDeviceSurfacePresentModesKHR(physical_, surface_, &count, modes.data());
    if (present_mode_ == PresentMode::Off && std::ranges::contains(modes, VK_PRESENT_MODE_IMMEDIATE_KHR)) {
        return VK_PRESENT_MODE_IMMEDIATE_KHR;
    }
    if (present_mode_ != PresentMode::VSync && std::ranges::contains(modes, VK_PRESENT_MODE_MAILBOX_KHR)) {
        return VK_PRESENT_MODE_MAILBOX_KHR;
    }
    return VK_PRESENT_MODE_FIFO_KHR; // the one every driver has
}

void Gpu::SetPresentMode(PresentMode mode) {
    present_mode_ = mode;
    CreateSwapchain();
}

void Gpu::CreateSwapchain() {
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
    can_show_ = extent.width != 0 && extent.height != 0;
    if (!can_show_) {
        return;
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
    info.presentMode = PickPresentMode();
    holds_frames_.store(info.presentMode == VK_PRESENT_MODE_FIFO_KHR);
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
    rendered_.resize(count);
    for (std::uint32_t i = 0; i < count; i++) {
        VkSemaphoreCreateInfo semaphore = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        Check(vkCreateSemaphore(device_, &semaphore, nullptr, &rendered_[i]), "vkCreateSemaphore");
    }
}

} // namespace noktus
