// Instance creation, device choice and swapchain setup derive from Kazarov's gfx/renderer.cpp and gfx/requirements.cpp, by
// TheMoonPeople, under the MIT licence: see CREDITS.md.

#include "vulkan/gpu.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <initializer_list>
#include <span>
#include <stdexcept>
#include <string_view>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h> // QueryPerformanceFrequency: the host's clock, as Windows' steady_clock counts it
#endif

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

Gpu::Gpu(const VulkanHost &host) : host_(host), present_mode_(host.present_mode), display_output_(host.display_output), hdr_brightness_(HeldBrightness(host.paper_white, host.peak_brightness)) {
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
        vmaDestroyAllocator(allocator_);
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
    const VkPhysicalDeviceMemoryProperties &memory = memory_properties_;
    for (std::uint32_t i = 0; i < memory.memoryTypeCount; i++) {
        if ((allowed & (1u << i)) != 0 && (memory.memoryTypes[i].propertyFlags & wanted) == wanted) {
            return i;
        }
    }
    throw std::runtime_error("no suitable GPU memory");
}

// What's held is tallied here, so that a report can say what's held and a failure what there was when it failed: a driver may refuse a block for want of
// memory or for having handed out as many as it will.
void Gpu::Held(VmaAllocation allocation) const {
    VmaAllocationInfo info;
    vmaGetAllocationInfo(allocator_, allocation, &info);
    // By the heap, not what was asked: memory the CPU writes to can be the GPU's own, as it is with resizable BAR.
    const bool device = (memory_properties_.memoryHeaps[memory_properties_.memoryTypes[info.memoryType].heapIndex].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0;
    const std::scoped_lock hand(memory_lock_);
    held_[allocation] = {info.size, device};
    in_use_.objects++;
    (device ? in_use_.device_bytes : in_use_.host_bytes) += info.size;
    in_use_.most_objects = std::max(in_use_.most_objects, in_use_.objects);
    in_use_.most_device_bytes = std::max(in_use_.most_device_bytes, in_use_.device_bytes);
}

void Gpu::Released(VmaAllocation allocation) const {
    const std::scoped_lock hand(memory_lock_);
    const auto             found = held_.find(allocation);
    if (found == held_.end()) {
        return;
    }
    in_use_.objects--;
    (found->second.device ? in_use_.device_bytes : in_use_.host_bytes) -= found->second.size;
    held_.erase(found);
}

void Gpu::OutOfMemory(VkResult result, VkDeviceSize size, bool device) const {
    const std::scoped_lock hand(memory_lock_);
    throw std::runtime_error(std::format("allocating GPU memory failed: {}, asking for {:.1f} MB of {} memory with {} objects held, {:.0f} MB in the GPU's memory and {:.0f} MB in the host's",
                                         static_cast<int>(result), static_cast<double>(size) / 1048576.0, device ? "the GPU's" : "the host's", in_use_.objects,
                                         static_cast<double>(in_use_.device_bytes) / 1048576.0, static_cast<double>(in_use_.host_bytes) / 1048576.0));
}

// The largest of the GPU's own heaps: on a card, its memory; other device-local heaps are small windows the CPU writes through.
Gpu::HeapRoom Gpu::Room() const {
    VkPhysicalDeviceMemoryBudgetPropertiesEXT heaps = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2         properties = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2};
    if (knows_budget_) {
        properties.pNext = &heaps;
    }
    vkGetPhysicalDeviceMemoryProperties2(physical_, &properties);
    HeapRoom room;
    for (std::uint32_t i = 0; i < properties.memoryProperties.memoryHeapCount; i++) {
        const VkMemoryHeap &heap = properties.memoryProperties.memoryHeaps[i];
        if ((heap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0 && heap.size > room.size) {
            room.size = heap.size;
            room.budget = knows_budget_ ? heaps.heapBudget[i] : 0;
            room.usage = knows_budget_ ? heaps.heapUsage[i] : 0;
        }
    }
    return room;
}

GpuMemory Gpu::TakeMemoryInUse() const {
    const HeapRoom room = Room();
    std::vector<VmaBudget> budgets(memory_properties_.memoryHeapCount);
    vmaGetHeapBudgets(allocator_, budgets.data());
    std::uint64_t blocks = 0;
    for (const VmaBudget &budget : budgets) {
        blocks += budget.statistics.blockCount;
    }
    const std::scoped_lock hand(memory_lock_);
    GpuMemory              taken = in_use_;
    taken.blocks = blocks;
    taken.device_budget = room.budget;
    taken.device_usage = room.usage;
    in_use_.most_objects = in_use_.objects;
    in_use_.most_device_bytes = in_use_.device_bytes;
    return taken;
}

// An image with memory of its own in the GPU's: shared with others in a block, or a block of its own where the driver would rather.
VmaAllocation Gpu::MakeImageMemory(const VkImageCreateInfo &info, VkImage *image) const {
    VmaAllocationCreateInfo wanted = {};
    wanted.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    VmaAllocation allocation = VK_NULL_HANDLE;
    const VkResult result = vmaCreateImage(allocator_, &info, &wanted, image, &allocation, nullptr);
    if (result != VK_SUCCESS) {
        VkMemoryRequirements needs = {};
        VkImage              probe = VK_NULL_HANDLE;
        if (vkCreateImage(device_, &info, nullptr, &probe) == VK_SUCCESS) {
            vkGetImageMemoryRequirements(device_, probe, &needs);
            vkDestroyImage(device_, probe, nullptr);
        }
        OutOfMemory(result, needs.size, true);
    }
    Held(allocation);
    return allocation;
}

// The memory types outside the GPU's own heaps; 0, as on an integrated GPU where every type is the device's, for any.
std::uint32_t Gpu::HostTypes() const {
    std::uint32_t host = 0;
    for (std::uint32_t i = 0; i < memory_properties_.memoryTypeCount; i++) {
        if ((memory_properties_.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) == 0) {
            host |= 1u << i;
        }
    }
    return host;
}

Buffer Gpu::MakeBuffer(VkDeviceSize size, VkBufferUsageFlags usage, Placement placement) const {
    Buffer             buffer;
    VkBufferCreateInfo info = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = size;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    // Where the CPU writes and reads them as it always has: memory it sees, kept in step without flushing, mapped for good.
    VmaAllocationCreateInfo wanted = {};
    wanted.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT;
    wanted.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    if (placement == Placement::Device) {
        // The GPU's own memory, within its budget, and not the small window the CPU can write where there's other: the window is the Shared
        // buffers'. Where the budget's spent, below.
        wanted.flags = VMA_ALLOCATION_CREATE_WITHIN_BUDGET_BIT;
        wanted.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        std::uint32_t plain = 0;
        for (std::uint32_t i = 0; i < memory_properties_.memoryTypeCount; i++) {
            const VkMemoryPropertyFlags flags = memory_properties_.memoryTypes[i].propertyFlags;
            if ((flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) != 0 && (flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) == 0) {
                plain |= 1u << i;
            }
        }
        wanted.memoryTypeBits = plain; // 0, where every device type is visible (an integrated GPU): any
    } else if (placement == Placement::Shared && !host_.no_resizable_bar) {
        // Within the GPU's budget: past it VMA turns to the next kind of memory (the host's) rather than asking the driver for more of the
        // GPU's, which Windows grants and then pages out, and the small window without resizable BAR is soon spent.
        wanted.preferredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        wanted.flags |= VMA_ALLOCATION_CREATE_WITHIN_BUDGET_BIT;
    } else if (placement == Placement::Shared) {
        wanted.memoryTypeBits = HostTypes(); // as without resizable BAR, its window spent
    } else if (placement == Placement::Readback) {
        wanted.preferredFlags = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    } else {
        // Staging keeps out of the GPU's own memory where there's any other the CPU can map: a driver may list its small window first.
        wanted.memoryTypeBits = HostTypes();
    }
    VmaAllocationInfo made = {};
    VkResult          result = vmaCreateBuffer(allocator_, &info, &wanted, &buffer.buffer, &buffer.allocation, &made);
    if (result != VK_SUCCESS && placement == Placement::Device) {
        // The GPU's memory spent: memory the CPU sees does as well, filled by the same copies (slower to draw from, but drawn).
        wanted = {};
        wanted.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT;
        wanted.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        result = vmaCreateBuffer(allocator_, &info, &wanted, &buffer.buffer, &buffer.allocation, &made);
    }
    if (result != VK_SUCCESS) {
        OutOfMemory(result, size, placement == Placement::Shared || placement == Placement::Device);
    }
    buffer.mapped = made.pMappedData;
    Held(buffer.allocation);
    return buffer;
}

void Gpu::DestroyBuffer(Buffer &buffer) const {
    if (buffer.allocation != VK_NULL_HANDLE) {
        Released(buffer.allocation);
    }
    vmaDestroyBuffer(allocator_, buffer.buffer, buffer.allocation);
    buffer = {};
}

Image Gpu::MakeImage(std::uint32_t width, std::uint32_t height, std::uint32_t levels, VkImageUsageFlags usage, VkFormat format) const {
    Image image;
    image.width = width;
    image.height = height;
    image.levels = levels;
    VkImageCreateInfo info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = {width, height, 1};
    info.mipLevels = levels;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    image.allocation = MakeImageMemory(info, &image.image);
    VkImageViewCreateInfo view = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = image.image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = format;
    view.subresourceRange = {format == kShadowFormat ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1}; // depth alone, or colour
    Check(vkCreateImageView(device_, &view, nullptr, &image.view), "vkCreateImageView");
    return image;
}

void Gpu::DestroyImage(Image &image) const {
    if (image.depth != VK_NULL_HANDLE) {
        DestroyDepth(&image.depth, &image.depth_allocation, &image.depth_view);
    }
    vkDestroyImageView(device_, image.view, nullptr);
    if (image.allocation != VK_NULL_HANDLE) {
        Released(image.allocation);
    }
    vmaDestroyImage(allocator_, image.image, image.allocation);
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
    {
        const std::scoped_lock queue(queue_lock_);
        Check(vkQueueSubmit(queue_, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit");
        Check(vkQueueWaitIdle(queue_), "vkQueueWaitIdle");
    }
    vkFreeCommandBuffers(device_, pool_, 1, &commands);
}

VkResult Gpu::Present(const VkPresentInfoKHR &present) {
    const std::scoped_lock queue(queue_lock_);
    if (host_.before_present) {
        host_.before_present();
    }
    return vkQueuePresentKHR(queue_, &present);
}

void Gpu::MakeDepth(std::uint32_t width, std::uint32_t height, VkImage *image, VmaAllocation *allocation, VkImageView *view) const {
    VkImageCreateInfo info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = kDepthFormat;
    info.extent = {width, height, 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | (DepthReadable() ? VK_IMAGE_USAGE_SAMPLED_BIT : 0u);
    *allocation = MakeImageMemory(info, image);
    VkImageViewCreateInfo depth_view = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    depth_view.image = *image;
    depth_view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    depth_view.format = kDepthFormat;
    depth_view.subresourceRange = {kDepthAspects, 0, 1, 0, 1};
    Check(vkCreateImageView(device_, &depth_view, nullptr, view), "vkCreateImageView");
}

void Gpu::DestroyDepth(VkImage *image, VmaAllocation *allocation, VkImageView *view) const {
    vkDestroyImageView(device_, *view, nullptr);
    if (*allocation != VK_NULL_HANDLE) {
        Released(*allocation);
    }
    vmaDestroyImage(allocator_, *image, *allocation);
    *image = VK_NULL_HANDLE;
    *allocation = VK_NULL_HANDLE;
    *view = VK_NULL_HANDLE;
}

EnvironmentMap Gpu::MakeEnvironmentMap(std::uint32_t size) const {
    EnvironmentMap map;
    map.size = size;
    VkImageCreateInfo info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = kSceneFormat;
    info.extent = {size, size, 1};
    info.mipLevels = 1;
    info.arrayLayers = 6;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT; // faces drawn elsewhere copied in
    map.allocation = MakeImageMemory(info, &map.image);
    VkImageViewCreateInfo view = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = map.image;
    view.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
    view.format = kSceneFormat;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 6};
    Check(vkCreateImageView(device_, &view, nullptr, &map.cube), "vkCreateImageView");
    view.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    Check(vkCreateImageView(device_, &view, nullptr, &map.faces), "vkCreateImageView");
    return map;
}

void Gpu::DestroyEnvironmentMap(EnvironmentMap &map) const {
    if (map.image == VK_NULL_HANDLE) {
        return;
    }
    vkDestroyImageView(device_, map.cube, nullptr);
    vkDestroyImageView(device_, map.faces, nullptr);
    if (map.allocation != VK_NULL_HANDLE) {
        Released(map.allocation);
    }
    vmaDestroyImage(allocator_, map.image, map.allocation);
    map = {};
}

ShadowMap Gpu::MakeShadowMap(std::uint32_t size, std::uint32_t layers) const {
    ShadowMap map;
    map.size = size;
    map.count = std::min(layers, kMostCascades);
    VkImageCreateInfo info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = kShadowFormat;
    info.extent = {size, size, 1};
    info.mipLevels = 1;
    info.arrayLayers = map.count;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    map.allocation = MakeImageMemory(info, &map.image);
    VkImageViewCreateInfo view = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = map.image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    view.format = kShadowFormat;
    view.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, map.count};
    Check(vkCreateImageView(device_, &view, nullptr, &map.array), "vkCreateImageView");
    for (std::uint32_t layer = 0; layer < map.count; layer++) {
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, layer, 1};
        Check(vkCreateImageView(device_, &view, nullptr, &map.layers[layer]), "vkCreateImageView");
    }
    return map;
}

void Gpu::DestroyShadowMap(ShadowMap &map) const {
    if (map.image == VK_NULL_HANDLE) {
        return;
    }
    for (std::uint32_t layer = 0; layer < map.count; layer++) {
        vkDestroyImageView(device_, map.layers[layer], nullptr);
    }
    vkDestroyImageView(device_, map.array, nullptr);
    if (map.allocation != VK_NULL_HANDLE) {
        Released(map.allocation);
    }
    vmaDestroyImage(allocator_, map.image, map.allocation);
    map = {};
}

bool Gpu::DepthReadable() const {
    VkFormatProperties properties = {};
    vkGetPhysicalDeviceFormatProperties(physical_, kDepthFormat, &properties);
    return (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) != 0;
}

VkImageView Gpu::DepthReadView(VkImage image) const {
    VkImageViewCreateInfo info = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    info.image = image;
    info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    info.format = kDepthFormat;
    info.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    VkImageView view = VK_NULL_HANDLE;
    Check(vkCreateImageView(device_, &info, nullptr, &view), "vkCreateImageView");
    return view;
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
    const auto has = [&](const char *name) { return std::ranges::any_of(extensions, [&](const char *extension) { return std::strcmp(extension, name) == 0; }); };
    if (host_.paced && host_.create_surface && InstanceHasExtension(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME) && !has(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME)) {
        extensions.push_back(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
    }
    // HDR's colour spaces belong to this one.
    if (host_.create_surface && InstanceHasExtension(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME) && !has(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME)) {
        extensions.push_back(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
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
            device_type_ = properties.deviceType;
            largest_image_ = properties.limits.maxImageDimension2D;
            VkPhysicalDeviceFeatures features = {};
            vkGetPhysicalDeviceFeatures(device, &features);
            most_anisotropy_ = features.samplerAnisotropy == VK_TRUE ? static_cast<int>(properties.limits.maxSamplerAnisotropy) : 0;
            compressed_textures_ = features.textureCompressionBC == VK_TRUE;
            independent_blend_ = features.independentBlend == VK_TRUE;
            clip_distance_ = features.shaderClipDistance == VK_TRUE;
            widest_line_ = features.wideLines == VK_TRUE ? properties.limits.lineWidthRange[1] : 1.0f;
            can_blit_depth_ = (depth.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT) != 0 && (depth.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT) != 0;
            std::uint32_t families = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(device, &families, nullptr);
            std::vector<VkQueueFamilyProperties> family_properties(families);
            vkGetPhysicalDeviceQueueFamilyProperties(device, &families, family_properties.data());
            timestamp_bits_ = family < families ? family_properties[family].timestampValidBits : 0;
            timestamp_period_ = properties.limits.timestampPeriod;
        }
    }
    if (best < 0) {
        throw std::runtime_error("no Vulkan 1.3 device has what the renderer needs");
    }
}

void Gpu::CreateDevice() {
    vkGetPhysicalDeviceMemoryProperties(physical_, &memory_properties_);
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
    // Wanted, not needed: without it a display tone maps as if it knew nothing of the picture.
    const bool hdr_metadata = surface_ != VK_NULL_HANDLE && HasExtension(physical_, VK_EXT_HDR_METADATA_EXTENSION_NAME);
    if (hdr_metadata) {
        extensions.push_back(VK_EXT_HDR_METADATA_EXTENSION_NAME);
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
    VkPhysicalDevicePresentId2FeaturesKHR    present_id2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR};
    VkPhysicalDevicePresentTimingFeaturesEXT present_timing = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_TIMING_FEATURES_EXT};
    can_time_presents_ = CanTimePresents();
    if (can_time_presents_) {
        extensions.push_back(VK_EXT_PRESENT_TIMING_EXTENSION_NAME);
        extensions.push_back(VK_KHR_PRESENT_ID_2_EXTENSION_NAME);
        extensions.push_back(VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME);
        present_id2.presentId2 = VK_TRUE;
        present_timing.presentTiming = VK_TRUE;
        present_timing.presentAtAbsoluteTime = VK_TRUE;
        present_id2.pNext = features13.pNext;
        present_timing.pNext = &present_id2;
        features13.pNext = &present_timing;
    }
    // Wanted, not needed: the GPU's clock read beside the host's, so reports can say when the GPU began and ended each frame (present timing takes the
    // same, above). Drivers that predate its KHR name give it as EXT.
    const char *calibrated = HasExtension(physical_, VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME) ? VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME
                             : HasExtension(physical_, VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME) ? VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME
                                                                                                    : nullptr;
    if (calibrated != nullptr && !can_time_presents_) {
        extensions.push_back(calibrated);
    }
    // Wanted, not needed: a pass with no depth attached, for surfaces that haven't needed theirs yet. Without it every surface wanting depth of its own has it
    // from the start, a picture's worth of memory each, which most never use.
    VkPhysicalDeviceDynamicRenderingUnusedAttachmentsFeaturesEXT unused_attachments = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_UNUSED_ATTACHMENTS_FEATURES_EXT};
    if (HasExtension(physical_, VK_EXT_DYNAMIC_RENDERING_UNUSED_ATTACHMENTS_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 offered = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        offered.pNext = &unused_attachments;
        vkGetPhysicalDeviceFeatures2(physical_, &offered);
        renders_without_depth_ = unused_attachments.dynamicRenderingUnusedAttachments == VK_TRUE;
    }
    if (renders_without_depth_) {
        extensions.push_back(VK_EXT_DYNAMIC_RENDERING_UNUSED_ATTACHMENTS_EXTENSION_NAME);
        unused_attachments.pNext = features13.pNext;
        features13.pNext = &unused_attachments;
    }
    // Wanted, not needed: what the system lets the game have of the GPU's memory, for reports.
    knows_budget_ = HasExtension(physical_, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    if (knows_budget_) {
        extensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    }
    // The spec requires enabling this wherever it's offered.
    if (HasExtension(physical_, "VK_KHR_portability_subset")) {
        extensions.push_back("VK_KHR_portability_subset");
    }
    VkPhysicalDeviceFeatures features = {};
    features.samplerAnisotropy = most_anisotropy_ > 0 ? VK_TRUE : VK_FALSE;
    features.textureCompressionBC = compressed_textures_ ? VK_TRUE : VK_FALSE; // the surfaces' normal maps (BC5) and occlusion (BC4)
    features.independentBlend = independent_blend_ ? VK_TRUE : VK_FALSE; // motion's images blend apart from the scene
    features.wideLines = widest_line_ > 1.0f ? VK_TRUE : VK_FALSE;      // lines as wide as the render scale, so supersampling doesn't thin them
    features.shaderClipDistance = clip_distance_ ? VK_TRUE : VK_FALSE;  // casters cut at their height (shadow.vert's CUT)
    VkDeviceCreateInfo info = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    info.pNext = &features13;
    info.pEnabledFeatures = &features;
    info.queueCreateInfoCount = 1;
    info.pQueueCreateInfos = &queue;
    info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();
    Check(vkCreateDevice(physical_, &info, nullptr, &device_), "vkCreateDevice");
    vkGetDeviceQueue(device_, queue_family_, 0, &queue_);
    VmaAllocatorCreateInfo allocator = {};
    allocator.flags = knows_budget_ ? VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT : 0;
    allocator.physicalDevice = physical_;
    allocator.device = device_;
    allocator.instance = instance_;
    allocator.vulkanApiVersion = VK_API_VERSION_1_3;
    Check(vmaCreateAllocator(&allocator, &allocator_), "vmaCreateAllocator");
    if (can_wait) {
        wait_for_present_ = reinterpret_cast<PFN_vkWaitForPresentKHR>(vkGetDeviceProcAddr(device_, "vkWaitForPresentKHR"));
    }
    if (hdr_metadata) {
        set_hdr_metadata_ = reinterpret_cast<PFN_vkSetHdrMetadataEXT>(vkGetDeviceProcAddr(device_, "vkSetHdrMetadataEXT"));
    }
    if (can_time_presents_) {
        set_timing_queue_size_ = reinterpret_cast<PFN_vkSetSwapchainPresentTimingQueueSizeEXT>(vkGetDeviceProcAddr(device_, "vkSetSwapchainPresentTimingQueueSizeEXT"));
        get_timing_properties_ = reinterpret_cast<PFN_vkGetSwapchainTimingPropertiesEXT>(vkGetDeviceProcAddr(device_, "vkGetSwapchainTimingPropertiesEXT"));
        get_time_domains_ = reinterpret_cast<PFN_vkGetSwapchainTimeDomainPropertiesEXT>(vkGetDeviceProcAddr(device_, "vkGetSwapchainTimeDomainPropertiesEXT"));
        get_past_timing_ = reinterpret_cast<PFN_vkGetPastPresentationTimingEXT>(vkGetDeviceProcAddr(device_, "vkGetPastPresentationTimingEXT"));
        get_calibrated_timestamps_ = reinterpret_cast<PFN_vkGetCalibratedTimestampsKHR>(vkGetDeviceProcAddr(device_, "vkGetCalibratedTimestampsKHR"));
    }
    if (get_calibrated_timestamps_ == nullptr && calibrated != nullptr) {
        get_calibrated_timestamps_ = reinterpret_cast<PFN_vkGetCalibratedTimestampsKHR>(
            vkGetDeviceProcAddr(device_, calibrated == std::string_view(VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME) ? "vkGetCalibratedTimestampsKHR" : "vkGetCalibratedTimestampsEXT"));
    }
    // The GPU's counter is read only where the driver says it can be, and beside the host's clock the game's own runs on, where it can be too, in one call.
    if (get_calibrated_timestamps_ != nullptr && timestamp_bits_ != 0) {
        const bool khr = calibrated == nullptr || calibrated == std::string_view(VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME);
        const auto get_readable = reinterpret_cast<PFN_vkGetPhysicalDeviceCalibrateableTimeDomainsKHR>(
            vkGetInstanceProcAddr(instance_, khr ? "vkGetPhysicalDeviceCalibrateableTimeDomainsKHR" : "vkGetPhysicalDeviceCalibrateableTimeDomainsEXT"));
        std::array<VkTimeDomainKHR, 16> readable;
        std::uint32_t                   readable_count = static_cast<std::uint32_t>(readable.size());
        if (get_readable != nullptr && get_readable(physical_, &readable_count, readable.data()) >= 0) {
            const auto can_read = [&](VkTimeDomainKHR domain) { return std::ranges::contains(std::span(readable).first(readable_count), domain); };
            reads_gpu_clock_ = can_read(VK_TIME_DOMAIN_DEVICE_KHR);
#ifdef _WIN32
            constexpr VkTimeDomainKHR kHostDomain = VK_TIME_DOMAIN_QUERY_PERFORMANCE_COUNTER_KHR;
            LARGE_INTEGER             frequency = {};
            host_tick_ = QueryPerformanceFrequency(&frequency) && frequency.QuadPart > 0 ? 1.0 / static_cast<double>(frequency.QuadPart) : 0.0;
#else
            constexpr VkTimeDomainKHR kHostDomain = VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR;
            host_tick_ = 1e-9;
#endif
            host_domain_readable_ = reads_gpu_clock_ && host_tick_ > 0.0 && can_read(kHostDomain);
            host_domain_ = kHostDomain;
        }
    }
}

bool Gpu::CanTimePresents() {
    if (!host_.paced || !host_.target_present_times || surface_ == VK_NULL_HANDLE || !InstanceHasExtension(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME) ||
        !HasExtension(physical_, VK_EXT_PRESENT_TIMING_EXTENSION_NAME) || !HasExtension(physical_, VK_KHR_PRESENT_ID_2_EXTENSION_NAME) ||
        !HasExtension(physical_, VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME)) {
        return false;
    }
    VkPhysicalDevicePresentId2FeaturesKHR    id2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR};
    VkPhysicalDevicePresentTimingFeaturesEXT timing = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_TIMING_FEATURES_EXT};
    timing.pNext = &id2;
    VkPhysicalDeviceFeatures2 offered = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    offered.pNext = &timing;
    vkGetPhysicalDeviceFeatures2(physical_, &offered);
    if (id2.presentId2 != VK_TRUE || timing.presentTiming != VK_TRUE || timing.presentAtAbsoluteTime != VK_TRUE) {
        return false;
    }
    VkPresentTimingSurfaceCapabilitiesEXT surface_timing = {VK_STRUCTURE_TYPE_PRESENT_TIMING_SURFACE_CAPABILITIES_EXT};
    VkSurfaceCapabilitiesPresentId2KHR    surface_id = {VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_PRESENT_ID_2_KHR};
    surface_timing.pNext = &surface_id;
    VkSurfaceCapabilities2KHR             capabilities = {VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR};
    capabilities.pNext = &surface_timing;
    VkPhysicalDeviceSurfaceInfo2KHR surface = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SURFACE_INFO_2_KHR};
    surface.surface = surface_;
    const auto get_capabilities = reinterpret_cast<PFN_vkGetPhysicalDeviceSurfaceCapabilities2KHR>(vkGetInstanceProcAddr(instance_, "vkGetPhysicalDeviceSurfaceCapabilities2KHR"));
    if (get_capabilities == nullptr || get_capabilities(physical_, &surface, &capabilities) != VK_SUCCESS || surface_id.presentId2Supported != VK_TRUE) {
        return false;
    }
    // Times are aimed at the first pixel being seen, so that's the best to hear back about.
    for (const VkPresentStageFlagsEXT stage : {VK_PRESENT_STAGE_IMAGE_FIRST_PIXEL_VISIBLE_BIT_EXT, VK_PRESENT_STAGE_IMAGE_FIRST_PIXEL_OUT_BIT_EXT}) {
        if ((surface_timing.presentStageQueries & stage) != 0) {
            shown_stage_ = stage;
            return surface_timing.presentTimingSupported == VK_TRUE && surface_timing.presentAtAbsoluteTimeSupported == VK_TRUE;
        }
    }
    return false;
}

// False if none of its clocks can be read against this one.
bool Gpu::ChooseTimeDomain() {
    std::array<VkTimeDomainKHR, 16> domains;
    std::array<std::uint64_t, 16>   ids;
    VkSwapchainTimeDomainPropertiesEXT properties = {VK_STRUCTURE_TYPE_SWAPCHAIN_TIME_DOMAIN_PROPERTIES_EXT};
    properties.timeDomainCount = static_cast<std::uint32_t>(domains.size());
    properties.pTimeDomains = domains.data();
    properties.pTimeDomainIds = ids.data();
    std::uint64_t counter = 0;
    if (get_time_domains_(device_, swapchain_, &properties, &counter) < 0) {
        return false;
    }
    VkPhysicalDeviceProperties device;
    vkGetPhysicalDeviceProperties(physical_, &device);
    const auto get_readable = reinterpret_cast<PFN_vkGetPhysicalDeviceCalibrateableTimeDomainsKHR>(vkGetInstanceProcAddr(instance_, "vkGetPhysicalDeviceCalibrateableTimeDomainsKHR"));
    std::array<VkTimeDomainKHR, 16> readable;
    std::uint32_t                   readable_count = static_cast<std::uint32_t>(readable.size());
    if (get_readable == nullptr || get_readable(physical_, &readable_count, readable.data()) < 0) {
        return false;
    }
    const auto can_read = [&](VkTimeDomainKHR domain) { return std::ranges::contains(std::span(readable).first(readable_count), domain); };
    bool found = false;
    for (std::uint32_t i = 0; i < properties.timeDomainCount; i++) {
        // Device time counts in ticks of the GPU's timestamps, and targets in nanoseconds, so the two only agree when one is the other.
        const bool usable = domains[i] == VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR || (domains[i] == VK_TIME_DOMAIN_DEVICE_KHR && device.limits.timestampPeriod == 1.0f && !found);
        if (usable && can_read(domains[i])) {
            present_clock_ = domains[i];
            present_domain_ = ids[i];
            found = true;
        }
    }
    return found;
}

std::optional<double> Gpu::FixedRefresh() const {
    VkSwapchainTimingPropertiesEXT properties = {VK_STRUCTURE_TYPE_SWAPCHAIN_TIMING_PROPERTIES_EXT};
    std::uint64_t                  counter = 0;
    if (get_timing_properties_(device_, swapchain_, &properties, &counter) != VK_SUCCESS || properties.refreshDuration == 0 || properties.refreshInterval == 0) {
        return 0.0;
    }
    if (properties.refreshInterval != properties.refreshDuration) {
        return std::nullopt;
    }
    return static_cast<double>(properties.refreshDuration) * 1e-9;
}

std::optional<GpuClockReading> Gpu::GpuClock() const {
    if (!reads_gpu_clock_) {
        return std::nullopt;
    }
    std::array<VkCalibratedTimestampInfoKHR, 2> infos = {};
    infos[0] = {VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR};
    infos[0].timeDomain = VK_TIME_DOMAIN_DEVICE_KHR;
    infos[1] = {VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR};
    infos[1].timeDomain = host_domain_;
    const std::uint32_t          count = host_domain_readable_ ? 2u : 1u;
    std::array<std::uint64_t, 2> times = {};
    std::uint64_t                deviation = 0;
    if (get_calibrated_timestamps_(device_, count, infos.data(), times.data(), &deviation) != VK_SUCCESS) {
        return std::nullopt;
    }
    GpuClockReading reading;
    reading.ticks = times[0];
    if (count == 2) {
        reading.host = static_cast<double>(times[1]) * host_tick_;
        reading.deviation = static_cast<double>(deviation) * 1e-9;
    }
    return reading;
}

std::uint64_t Gpu::PresentClock() const {
    VkCalibratedTimestampInfoKHR info = {VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR};
    info.timeDomain = present_clock_;
    std::uint64_t time = 0;
    std::uint64_t deviation = 0;
    return get_calibrated_timestamps_(device_, 1, &info, &time, &deviation) == VK_SUCCESS ? time : 0;
}

bool Gpu::TakeShown(std::vector<ShownFrame> *frames, bool *clock_lost) {
    std::array<std::array<VkPresentStageTimeEXT, 2>, kPresentReports> stages;
    std::array<VkPastPresentationTimingEXT, kPresentReports>          timings;
    for (std::size_t i = 0; i < timings.size(); i++) {
        timings[i] = {VK_STRUCTURE_TYPE_PAST_PRESENTATION_TIMING_EXT};
        timings[i].presentStageCount = static_cast<std::uint32_t>(stages[i].size());
        timings[i].pPresentStages = stages[i].data();
    }
    VkPastPresentationTimingInfoEXT info = {VK_STRUCTURE_TYPE_PAST_PRESENTATION_TIMING_INFO_EXT};
    info.swapchain = swapchain_;
    VkPastPresentationTimingPropertiesEXT past = {VK_STRUCTURE_TYPE_PAST_PRESENTATION_TIMING_PROPERTIES_EXT};
    past.presentationTimingCount = kPresentReports;
    past.pPresentationTimings = timings.data();
    if (get_past_timing_(device_, &info, &past) < 0) {
        return true; // the next present finds out about the swapchain
    }
    const bool same = !timing_counter_ || past.timingPropertiesCounter == *timing_counter_;
    timing_counter_ = past.timingPropertiesCounter;
    for (std::uint32_t i = 0; i < past.presentationTimingCount; i++) {
        const VkPastPresentationTimingEXT &timing = timings[i];
        *clock_lost = *clock_lost || timing.timeDomainId != present_domain_;
        if (timing.reportComplete != VK_TRUE) {
            continue;
        }
        ShownFrame frame;
        frame.target = timing.targetTime;
        for (std::uint32_t stage = 0; stage < timing.presentStageCount; stage++) {
            (timing.pPresentStages[stage].stage == shown_stage_ ? frame.shown : frame.ready) = timing.pPresentStages[stage].time;
        }
        frames->push_back(frame);
    }
    return same;
}

void Gpu::TimePresent(TimedPresent *timed, const std::uint64_t *id, std::uint64_t target, bool report) const {
    timed->id.swapchainCount = 1;
    timed->id.pPresentIds = id;
    // Aimed at a refresh, and rounding either way mustn't move it to the next.
    timed->timing.flags = target != 0 ? VK_PRESENT_TIMING_INFO_PRESENT_AT_NEAREST_REFRESH_CYCLE_BIT_EXT : 0;
    timed->timing.targetTime = target;
    timed->timing.timeDomainId = present_domain_;
    timed->timing.presentStageQueries = report ? VK_PRESENT_STAGE_QUEUE_OPERATIONS_END_BIT_EXT | shown_stage_ : 0;
    timed->timings.pNext = &timed->id;
    timed->timings.swapchainCount = 1;
    timed->timings.pTimingInfos = &timed->timing;
}

void Gpu::StopTimingPresents(bool for_good) {
    can_time_presents_ = can_time_presents_ && !for_good;
    skip_timing_ = true;
    CreateSwapchain();
    skip_timing_ = false;
}

VkResult Gpu::WaitForPresent(std::uint64_t id, std::uint64_t timeout_nanoseconds) const {
    return wait_for_present_(device_, swapchain_, id, timeout_nanoseconds);
}

HdrBrightness HeldBrightness(float paper_white, float peak) {
    const float held_peak = std::max(peak, 1.0f);
    return {std::clamp(paper_white, 1.0f, held_peak), held_peak};
}

VkHdrMetadataEXT MakeHdrMetadata(HdrBrightness brightness) {
    VkHdrMetadataEXT metadata = {VK_STRUCTURE_TYPE_HDR_METADATA_EXT};
    // Rec.2020 and D65, what HDR10 is sent in.
    metadata.displayPrimaryRed = {0.708f, 0.292f};
    metadata.displayPrimaryGreen = {0.170f, 0.797f};
    metadata.displayPrimaryBlue = {0.131f, 0.046f};
    metadata.whitePoint = {0.3127f, 0.3290f};
    metadata.maxLuminance = brightness.peak;
    metadata.minLuminance = 0.0f;
    metadata.maxContentLightLevel = brightness.peak;
    metadata.maxFrameAverageLightLevel = brightness.paper_white; // a whole frame past SDR's white is rare in this game, and nothing measures it
    return metadata;
}

VkSurfaceFormatKHR ChooseSurfaceFormat(std::span<const VkSurfaceFormatKHR> offered, DisplayOutput output) {
    const auto find = [&](VkColorSpaceKHR space, std::initializer_list<VkFormat> wanted) {
        return std::ranges::find_if(offered, [&](const VkSurfaceFormatKHR &format) { return format.colorSpace == space && std::ranges::contains(wanted, format.format); });
    };
    if (output == DisplayOutput::Hdr10) {
        const auto found = find(VK_COLOR_SPACE_HDR10_ST2084_EXT, {VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_FORMAT_A2R10G10B10_UNORM_PACK32});
        if (found != offered.end()) {
            return *found;
        }
    }
    if (output != DisplayOutput::Sdr) {
        const auto found = find(VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT, {VK_FORMAT_R16G16B16A16_SFLOAT});
        if (found != offered.end()) {
            return *found;
        }
    }
    const auto found = find(VK_COLOR_SPACE_SRGB_NONLINEAR_KHR, {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM});
    return found != offered.end() ? *found : offered.front();
}

std::vector<VkSurfaceFormatKHR> Gpu::SurfaceFormats() const {
    std::uint32_t count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface_, &count, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(count);
    vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface_, &count, formats.data());
    return formats;
}

VkSurfaceFormatKHR Gpu::PickFormat() const {
    return ChooseSurfaceFormat(SurfaceFormats(), display_output_);
}

std::string Gpu::OfferedFormats() const {
    std::string offered;
    for (const VkSurfaceFormatKHR &format : SurfaceFormats()) {
        offered += std::format("{}{}/{}", offered.empty() ? "" : " ", static_cast<int>(format.format), static_cast<int>(format.colorSpace));
    }
    return offered;
}

void Gpu::DestroySwapchain() {
    for (VkSemaphore semaphore : rendered_) {
        vkDestroySemaphore(device_, semaphore, nullptr);
    }
    rendered_.clear();
    for (VkImageView view : image_views_) {
        vkDestroyImageView(device_, view, nullptr);
    }
    image_views_.clear();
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

void Gpu::SetDisplayOutput(DisplayOutput output) {
    display_output_ = output;
    CreateSwapchain();
}

void Gpu::SetHdrBrightness(HdrBrightness brightness) {
    hdr_brightness_ = brightness;
    SendHdrMetadata();
}

void Gpu::SendHdrMetadata() const {
    if (set_hdr_metadata_ == nullptr || !can_show_ || image_color_space_ != VK_COLOR_SPACE_HDR10_ST2084_EXT) {
        return;
    }
    const VkHdrMetadataEXT metadata = MakeHdrMetadata(hdr_brightness_);
    set_hdr_metadata_(device_, 1, &swapchain_, &metadata);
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
    times_presents_.store(false);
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
    info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.preTransform = capabilities.currentTransform;
    info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    info.presentMode = PickPresentMode();
    holds_frames_.store(info.presentMode == VK_PRESENT_MODE_FIFO_KHR);
    // Only these modes take a time, and of them FIFO is the one asked for here.
    times_presents_.store(can_time_presents_ && !skip_timing_ && info.presentMode == VK_PRESENT_MODE_FIFO_KHR);
    info.flags = TimesPresents() ? VK_SWAPCHAIN_CREATE_PRESENT_TIMING_BIT_EXT | VK_SWAPCHAIN_CREATE_PRESENT_ID_2_BIT_KHR : 0;
    info.clipped = VK_TRUE;
    const VkSwapchainKHR old = swapchain_;
    info.oldSwapchain = old;
    Check(vkCreateSwapchainKHR(device_, &info, nullptr, &swapchain_), "vkCreateSwapchainKHR");
    if (old != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(device_, old, nullptr);
    }
    if (TimesPresents()) {
        timing_counter_.reset();
        if (set_timing_queue_size_(device_, swapchain_, kPresentReports) != VK_SUCCESS || !ChooseTimeDomain()) {
            can_time_presents_ = false;
            CreateSwapchain();
            return;
        }
    }
    extent_ = extent;
    std::uint32_t count = 0;
    vkGetSwapchainImagesKHR(device_, swapchain_, &count, nullptr);
    images_.resize(count);
    vkGetSwapchainImagesKHR(device_, swapchain_, &count, images_.data());
    image_format_ = format.format;
    image_color_space_ = format.colorSpace;
    SendHdrMetadata();
    image_views_.resize(count);
    for (std::uint32_t i = 0; i < count; i++) {
        VkImageViewCreateInfo view = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image = images_[i];
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = format.format;
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        Check(vkCreateImageView(device_, &view, nullptr, &image_views_[i]), "vkCreateImageView");
    }
    rendered_.resize(count);
    for (std::uint32_t i = 0; i < count; i++) {
        VkSemaphoreCreateInfo semaphore = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        Check(vkCreateSemaphore(device_, &semaphore, nullptr, &rendered_[i]), "vkCreateSemaphore");
    }
}

} // namespace noktus
