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
#include "mesh_vert.h"
#include "noktus/vulkan_renderer.hpp"

namespace noktus {

namespace {

constexpr std::uint32_t kFramesInFlight = 2;
constexpr float         kFrameWidth = 640.0f; // the 4:3 space 2D is laid out in
constexpr float         kFrameHeight = 480.0f;
constexpr VkDeviceSize  kVertexBytes = 16u << 20;
constexpr VkFormat      kColorFormat = VK_FORMAT_R8G8B8A8_UNORM;
constexpr VkFormat      kDepthFormat = VK_FORMAT_D32_SFLOAT_S8_UINT;
constexpr VkDeviceSize  kObjectStride = 512;
constexpr VkDeviceSize  kObjectBytes = kObjectStride * 16384;
constexpr VkDeviceSize  kMeshDataBytes = 32u << 20;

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

Mat4 Multiply(const Mat4 &a, const Mat4 &b) {
    Mat4 out{};
    for (std::size_t column = 0; column < 4; column++) {
        for (std::size_t row = 0; row < 4; row++) {
            float sum = 0.0f;
            for (std::size_t i = 0; i < 4; i++) {
                sum += a[i * 4 + row] * b[column * 4 + i];
            }
            out[column * 4 + row] = sum;
        }
    }
    return out;
}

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
    // Surfaces stay in one layout, so they can be drawn to and read from in order within a tick.
    bool           surface = false;
    // How a game's coordinates for this image land on its pixels.
    float          scale_x = 1.0f;
    float          scale_y = 1.0f;
    float          offset_x = 0.0f;
    float          offset_y = 0.0f;
    bool           shares_depth = false;
    // The size the game gives this image, and the axes along which it shows past that frame, as the window does.
    std::uint32_t  logical_width = 0;
    std::uint32_t  logical_height = 0;
    bool           extends_x = false;
    bool           extends_y = false;
    VkImage        depth = VK_NULL_HANDLE;
    VkDeviceMemory depth_memory = VK_NULL_HANDLE;
    VkImageView    depth_view = VK_NULL_HANDLE;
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
                for (Mesh &mesh : frame.retired_meshes) {
                    DestroyBuffer(mesh.vertices);
                    DestroyBuffer(mesh.indices);
                }
                DestroyBuffer(frame.vertices);
                DestroyBuffer(frame.objects);
                DestroyBuffer(frame.mesh_data);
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

    void CopyTexture(TextureId from, const TexelRect &rect, TextureId to, std::uint32_t x, std::uint32_t y) override {
        const auto source = textures_.find(from);
        const auto target = textures_.find(to);
        if (source == textures_.end() || target == textures_.end() || from == to) {
            return;
        }
        OneShot([&](VkCommandBuffer commands) {
            Barrier(commands, source->second.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                    VK_ACCESS_2_TRANSFER_READ_BIT, source->second.levels);
            Barrier(commands, target->second.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                    VK_ACCESS_2_TRANSFER_WRITE_BIT, target->second.levels);
            VkImageCopy copy = {};
            copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.srcOffset = {static_cast<std::int32_t>(rect.x), static_cast<std::int32_t>(rect.y), 0};
            copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.dstOffset = {static_cast<std::int32_t>(x), static_cast<std::int32_t>(y), 0};
            copy.extent = {rect.width, rect.height, 1};
            vkCmdCopyImage(commands, source->second.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target->second.image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
            Barrier(commands, source->second.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_2_SHADER_READ_BIT, source->second.levels);
            Barrier(commands, target->second.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_2_SHADER_READ_BIT, target->second.levels);
        });
    }

    void DestroyTexture(TextureId texture) override {
        const auto found = textures_.find(texture);
        if (found != textures_.end()) {
            if (texture == drawing_to_) {
                DrawTo(SurfaceId::None);
            }
            // The tick being recorded may already draw with it, so it lives until the GPU is done with this frame.
            frames_[frame_index_].retired.push_back(found->second);
            textures_.erase(found);
        }
    }

    MeshId CreateMesh(std::span<const Vertex3D> vertices, std::span<const std::uint32_t> indices) override {
        Mesh mesh;
        mesh.vertices = MakeBuffer(std::max<VkDeviceSize>(vertices.size() * sizeof(GpuVertex3D), 16), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        mesh.indices = MakeBuffer(std::max<VkDeviceSize>(indices.size_bytes(), 16), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        WriteVertices(static_cast<GpuVertex3D *>(mesh.vertices.mapped), vertices);
        std::memcpy(mesh.indices.mapped, indices.data(), indices.size_bytes());
        const auto id = static_cast<MeshId>(++next_mesh_);
        meshes_[id] = mesh;
        return id;
    }

    void UpdateMesh(MeshId id, std::uint32_t first, std::span<const Vertex3D> vertices) override {
        const auto found = meshes_.find(id);
        if (found != meshes_.end()) {
            // In a real frame this needs double buffering: recorded draws read this memory when the GPU reaches them.
            WriteVertices(static_cast<GpuVertex3D *>(found->second.vertices.mapped) + first, vertices);
        }
    }

    void DestroyMesh(MeshId id) override {
        const auto found = meshes_.find(id);
        if (found != meshes_.end()) {
            frames_[frame_index_].retired_meshes.push_back(found->second);
            meshes_.erase(found);
        }
    }

    SurfaceId Surface(const SurfaceDesc &desc) override {
        const std::uint32_t logical_width = desc.shares_scene_depth ? static_cast<std::uint32_t>(kFrameWidth) : std::max(desc.width, 1u);
        const std::uint32_t logical_height = desc.shares_scene_depth ? static_cast<std::uint32_t>(kFrameHeight) : std::max(desc.height, 1u);
        const bool          full_height = desc.shares_scene_depth || (desc.follows_window && static_cast<float>(logical_height) >= kFrameHeight);
        const bool          follows = desc.shares_scene_depth || desc.follows_window;
        // Whatever its logical width, an image that follows the window lays it over the 4:3 frame and keeps the sides.
        std::uint32_t width = follows ? target_width_ : static_cast<std::uint32_t>(std::lround(static_cast<float>(logical_width) * Scale()));
        std::uint32_t height = full_height ? target_height_ : static_cast<std::uint32_t>(std::lround(static_cast<float>(logical_height) * Scale()));
        width = std::max(width, 1u);
        height = std::max(height, 1u);
        const float scale_x = follows ? Scale() * kFrameWidth / static_cast<float>(logical_width) : static_cast<float>(width) / static_cast<float>(logical_width);
        const float scale_y = full_height ? Scale() : static_cast<float>(height) / static_cast<float>(logical_height);
        const float offset_x = follows ? OffsetX() : 0.0f;
        const float offset_y = full_height ? OffsetY() : 0.0f;
        Image image = MakeImage(width, height, 1,
                                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        image.surface = true;
        image.has_alpha = desc.has_alpha;
        image.scale_x = scale_x;
        image.scale_y = scale_y;
        image.offset_x = offset_x;
        image.offset_y = offset_y;
        image.shares_depth = desc.shares_scene_depth;
        image.logical_width = logical_width;
        image.logical_height = logical_height;
        image.extends_x = follows;
        image.extends_y = full_height;
        if (!desc.shares_scene_depth) {
            MakeDepth(image.width, image.height, &image.depth, &image.depth_memory, &image.depth_view);
        }
        OneShot([&](VkCommandBuffer commands) {
            Barrier(commands, image.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                    VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
            VkClearColorValue black = {{0.0f, 0.0f, 0.0f, 1.0f}};
            VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCmdClearColorImage(commands, image.image, VK_IMAGE_LAYOUT_GENERAL, &black, 1, &range);
            if (image.depth != VK_NULL_HANDLE) {
                BarrierDepth(commands, image.depth);
            }
        });
        const auto id = static_cast<TextureId>(++next_texture_);
        textures_[id] = image;
        return static_cast<SurfaceId>(id);
    }

    void DrawTo(SurfaceId surface) override {
        const auto id = static_cast<TextureId>(surface);
        if (id == drawing_to_) {
            return;
        }
        PauseRendering();
        drawing_to_ = id;
    }

    void GrabScreen(SurfaceId surface) override {
        const auto found = textures_.find(static_cast<TextureId>(surface));
        if (found == textures_.end()) {
            return;
        }
        const Image &image = found->second;
        Copy(target_, {0, 0, target_.logical_width, target_.logical_height}, image, {0, 0, image.logical_width, image.logical_height}, VK_FILTER_LINEAR);
    }

    void CopySceneDepth(const Rect &source) override {
        const Image &target = Drawing();
        if (target.depth == VK_NULL_HANDLE) {
            return;
        }
        Frame &frame = frames_[frame_index_];
        EnsureRendering(); // a first pass's clear has to come before the depth is read
        PauseRendering();
        const auto move = [&](VkImage image, VkImageLayout from, VkImageLayout to) {
            VkImageMemoryBarrier2 barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
            barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
            barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
            barrier.oldLayout = from;
            barrier.newLayout = to;
            barrier.image = image;
            barrier.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, 0, 1, 0, 1};
            VkDependencyInfo dependency = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
            dependency.imageMemoryBarrierCount = 1;
            dependency.pImageMemoryBarriers = &barrier;
            vkCmdPipelineBarrier2(frame.commands, &dependency);
        };
        constexpr VkImageLayout kAttachment = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        const auto              pixel = [](float value, float scale, float offset, std::uint32_t size) {
            return std::clamp(static_cast<std::int32_t>(std::lround(value * scale + offset)), 0, static_cast<std::int32_t>(size));
        };
        VkImageBlit blit = {};
        blit.srcSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
        blit.srcOffsets[0] = {pixel(source.x, target_.scale_x, target_.offset_x, target_.width), pixel(source.y, target_.scale_y, target_.offset_y, target_.height), 0};
        blit.srcOffsets[1] = {pixel(source.x + source.w, target_.scale_x, target_.offset_x, target_.width), pixel(source.y + source.h, target_.scale_y, target_.offset_y, target_.height), 1};
        blit.dstSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
        blit.dstOffsets[1] = {static_cast<std::int32_t>(target.width), static_cast<std::int32_t>(target.height), 1};
        move(depth_image_, kAttachment, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        move(target.depth, kAttachment, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        vkCmdBlitImage(frame.commands, depth_image_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target.depth, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);
        move(depth_image_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, kAttachment);
        move(target.depth, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, kAttachment);
    }

    TextureId SurfaceTexture(SurfaceId surface) override { return static_cast<TextureId>(surface); }

    TextureId LastFrame() override { return last_frame_; }

    void Blit(TextureId from, const TexelRect &from_rect, TextureId to, const TexelRect &to_rect, Filter filter) override {
        const auto source = textures_.find(from);
        const auto target = textures_.find(to);
        const bool from_screen = from == TextureId::None;
        const bool to_screen = to == TextureId::None;
        if ((!from_screen && source == textures_.end()) || (!to_screen && target == textures_.end())) {
            return;
        }
        const Image &a = from_screen ? target_ : source->second;
        const Image &b = to_screen ? target_ : target->second;
        Copy(a, from_rect, b, to_rect, filter == Filter::Nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
    }

    void SetCamera(const Camera &camera) override { camera_ = camera; }
    void SetPass(Pass) override {}
    void Clear(const Color &color, bool clear_color, float depth, bool clear_depth) override {
        Frame                                &frame = frames_[frame_index_];
        EnsureRendering();
        std::array<VkClearAttachment, 2> attachments = {};
        std::uint32_t                         count = 0;
        if (clear_color) {
            attachments[count].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            attachments[count].clearValue.color = {{color.r, color.g, color.b, Drawing().has_alpha ? color.a : 1.0f}};
            count++;
        }
        if (clear_depth) {
            attachments[count].aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
            attachments[count].clearValue.depthStencil = {depth, 0};
            count++;
        }
        if (count != 0) {
            VkClearRect rect = {{{0, 0}, {Drawing().width, Drawing().height}}, 0, 1};
            vkCmdClearAttachments(frame.commands, count, attachments.data(), 1, &rect);
        }
    }

    void ClearShadowVolumes() override {
        EnsureRendering();
        VkClearAttachment attachment = {};
        attachment.aspectMask = VK_IMAGE_ASPECT_STENCIL_BIT;
        attachment.clearValue.depthStencil = {0.0f, 0};
        VkClearRect rect = {{{0, 0}, {Drawing().width, Drawing().height}}, 0, 1};
        vkCmdClearAttachments(frames_[frame_index_].commands, 1, &attachment, 1, &rect);
    }

    void Draw(const MeshDraw &draw) override {
        const auto found = meshes_.find(draw.mesh);
        if (found != meshes_.end()) {
            RecordMesh(draw, found->second.vertices.buffer, 0, found->second.indices.buffer, 0);
        }
    }
    void Draw(const Draw2D &draw) override { Record2D(draw); }
    void Draw(std::span<const Vertex3D> vertices, std::span<const std::uint32_t> indices, const MeshDraw &draw) override {
        Frame             &frame = frames_[frame_index_];
        const VkDeviceSize vertex_bytes = vertices.size() * sizeof(GpuVertex3D);
        if (mesh_data_used_ + vertex_bytes + indices.size_bytes() + 16 > kMeshDataBytes) {
            return;
        }
        auto             *base = static_cast<std::uint8_t *>(frame.mesh_data.mapped);
        const VkDeviceSize vertex_offset = mesh_data_used_;
        WriteVertices(reinterpret_cast<GpuVertex3D *>(base + vertex_offset), vertices);
        const VkDeviceSize index_offset = (vertex_offset + vertex_bytes + 3) & ~VkDeviceSize{3};
        std::memcpy(base + index_offset, indices.data(), indices.size_bytes());
        mesh_data_used_ = (index_offset + indices.size_bytes() + 15) & ~VkDeviceSize{15};
        RecordMesh(draw, frame.mesh_data.buffer, vertex_offset, frame.mesh_data.buffer, index_offset);
    }

    void BeginTick() override {
        Frame &frame = frames_[frame_index_];
        Check(vkWaitForFences(device_, 1, &frame.done, VK_TRUE, UINT64_MAX), "vkWaitForFences");
        for (Image &image : frame.retired) {
            DestroyImage(image);
        }
        frame.retired.clear();
        for (Mesh &mesh : frame.retired_meshes) {
            DestroyBuffer(mesh.vertices);
            DestroyBuffer(mesh.indices);
        }
        frame.retired_meshes.clear();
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
        object_used_ = 0;
        mesh_data_used_ = 0;

        Barrier(frame.commands, target_.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0,
                VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
        BarrierDepth(frame.commands, depth_image_);
        drawing_to_ = TextureId::None;
        rendering_ = false;
        first_pass_ = true;
    }

    void EndTick() override {
        Frame &frame = frames_[frame_index_];
        EnsureRendering();
        PauseRendering();
        Barrier(frame.commands, target_.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        // The finished picture stays readable for the next tick's feedback effects.
        {
            const Image &last = textures_.at(last_frame_);
            VkImageCopy  copy = {};
            copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.extent = {target_width_, target_height_, 1};
            vkCmdCopyImage(frame.commands, target_.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, last.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
        }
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
    struct Mesh {
        Buffer vertices;
        Buffer indices;
    };

    struct Frame {
        VkCommandBuffer commands = VK_NULL_HANDLE;
        VkFence         done = VK_NULL_HANDLE;
        VkSemaphore     acquired = VK_NULL_HANDLE;
        Buffer          vertices;
        Buffer          objects;
        Buffer          mesh_data;
        std::vector<Image> retired;
        std::vector<Mesh>  retired_meshes;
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
        target_.scale_x = target_.scale_y = Scale();
        target_.offset_x = OffsetX();
        target_.offset_y = OffsetY();
        target_.logical_width = static_cast<std::uint32_t>(kFrameWidth);
        target_.logical_height = static_cast<std::uint32_t>(kFrameHeight);
        target_.extends_x = target_.extends_y = true;
        MakeDepth(target_width_, target_height_, &depth_image_, &depth_memory_, &depth_view_);
    }

    void MakeDepth(std::uint32_t width, std::uint32_t height, VkImage *image, VkDeviceMemory *memory, VkImageView *view) const {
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
        VkMemoryRequirements needs;
        vkGetImageMemoryRequirements(device_, *image, &needs);
        VkMemoryAllocateInfo allocate = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocate.allocationSize = needs.size;
        allocate.memoryTypeIndex = MemoryType(needs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        Check(vkAllocateMemory(device_, &allocate, nullptr, memory), "vkAllocateMemory");
        Check(vkBindImageMemory(device_, *image, *memory, 0), "vkBindImageMemory");
        VkImageViewCreateInfo depth_view = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        depth_view.image = *image;
        depth_view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        depth_view.format = kDepthFormat;
        depth_view.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, 0, 1, 0, 1};
        Check(vkCreateImageView(device_, &depth_view, nullptr, view), "vkCreateImageView");
    }

    const Image &Drawing() const { return drawing_to_ == TextureId::None ? target_ : textures_.at(drawing_to_); }

    void PauseRendering() {
        if (rendering_) {
            vkCmdEndRendering(frames_[frame_index_].commands);
            rendering_ = false;
            // Whatever comes next may read what was just drawn.
            VkMemoryBarrier2 memory = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
            memory.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            memory.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
            memory.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            memory.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
            VkDependencyInfo dependency = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
            dependency.memoryBarrierCount = 1;
            dependency.pMemoryBarriers = &memory;
            vkCmdPipelineBarrier2(frames_[frame_index_].commands, &dependency);
        }
    }

    void EnsureRendering() {
        if (rendering_) {
            return;
        }
        Frame       &frame = frames_[frame_index_];
        const Image &target = Drawing();
        const bool   screen = drawing_to_ == TextureId::None;
        const bool   clear = screen && first_pass_;
        VkRenderingAttachmentInfo color = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        color.imageView = target.view;
        color.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        color.loadOp = clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        color.clearValue.color = {{host_.clear_color.r, host_.clear_color.g, host_.clear_color.b, host_.clear_color.a}};
        const bool own_depth = target.depth_view != VK_NULL_HANDLE;
        VkRenderingAttachmentInfo depth = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        depth.imageView = own_depth ? target.depth_view : depth_view_;
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth.loadOp = screen && first_pass_ ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depth.clearValue.depthStencil = {0.0f, 0}; // reverse depth: 0 is far
        VkRenderingInfo rendering = {VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea.extent = {target.width, target.height};
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &color;
        rendering.pDepthAttachment = &depth;
        rendering.pStencilAttachment = &depth;
        vkCmdBeginRendering(frame.commands, &rendering);
        VkViewport viewport = {0.0f, 0.0f, static_cast<float>(target.width), static_cast<float>(target.height), 0.0f, 1.0f};
        vkCmdSetViewport(frame.commands, 0, 1, &viewport);
        rendering_ = true;
        if (screen) {
            first_pass_ = false;
        }
    }

    // A copy edge to edge takes what both images keep past their frames too.
    void Copy(const Image &from, const TexelRect &from_rect, const Image &to, const TexelRect &to_rect, VkFilter filter) {
        const auto covers = [](std::uint32_t start, std::uint32_t length, std::uint32_t frame) { return start == 0 && length >= frame; };
        const bool along_x = from.extends_x && to.extends_x && covers(from_rect.x, from_rect.width, from.logical_width) && covers(to_rect.x, to_rect.width, to.logical_width);
        const bool along_y = from.extends_y && to.extends_y && covers(from_rect.y, from_rect.height, from.logical_height) && covers(to_rect.y, to_rect.height, to.logical_height);
        const auto point = [](const Image &image, std::uint32_t x, std::uint32_t y) {
            return VkOffset2D{std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(x) * image.scale_x + image.offset_x)), 0, static_cast<std::int32_t>(image.width)),
                              std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(y) * image.scale_y + image.offset_y)), 0, static_cast<std::int32_t>(image.height))};
        };
        const auto corners = [&](const Image &image, const TexelRect &rect, VkOffset2D *low, VkOffset2D *high) {
            *low = point(image, rect.x, rect.y);
            *high = point(image, rect.x + rect.width, rect.y + rect.height);
            if (along_x) {
                low->x = 0;
                high->x = static_cast<std::int32_t>(image.width);
            }
            if (along_y) {
                low->y = 0;
                high->y = static_cast<std::int32_t>(image.height);
            }
        };
        VkOffset2D from_low, from_high, to_low, to_high;
        corners(from, from_rect, &from_low, &from_high);
        corners(to, to_rect, &to_low, &to_high);
        RecordBlit(from, from_low, from_high, to, to_low, to_high, filter);
    }

    void RecordBlit(const Image &from, VkOffset2D from_low, VkOffset2D from_high, const Image &to, VkOffset2D to_low, VkOffset2D to_high, VkFilter filter) {
        Frame &frame = frames_[frame_index_];
        EnsureRendering(); // a first pass's clear has to come before anything reads the screen
        PauseRendering();
        const bool plain_from = !from.surface && from.image != target_.image;
        const bool plain_to = !to.surface && to.image != target_.image;
        if (plain_from) {
            Barrier(frame.commands, from.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                    VK_ACCESS_2_MEMORY_READ_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT, from.levels);
        }
        if (plain_to) {
            Barrier(frame.commands, to.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                    VK_ACCESS_2_MEMORY_READ_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, to.levels);
        }
        VkImageBlit blit = {};
        blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        blit.srcOffsets[0] = {from_low.x, from_low.y, 0};
        blit.srcOffsets[1] = {from_high.x, from_high.y, 1};
        blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        blit.dstOffsets[0] = {to_low.x, to_low.y, 0};
        blit.dstOffsets[1] = {to_high.x, to_high.y, 1};
        vkCmdBlitImage(frame.commands, from.image, VK_IMAGE_LAYOUT_GENERAL, to.image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit, filter);
        VkMemoryBarrier2 memory = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
        memory.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        memory.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        memory.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        memory.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        VkDependencyInfo dependency = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dependency.memoryBarrierCount = 1;
        dependency.pMemoryBarriers = &memory;
        vkCmdPipelineBarrier2(frame.commands, &dependency);
        if (plain_from) {
            Barrier(frame.commands, from.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0,
                    VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT, from.levels);
        }
        if (plain_to) {
            Barrier(frame.commands, to.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                    VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT, to.levels);
        }
    }

    static void BarrierDepth(VkCommandBuffer commands, VkImage image) {
        VkImageMemoryBarrier2 barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        barrier.image = image;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, 0, 1, 0, 1};
        VkDependencyInfo dependency = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dependency.imageMemoryBarrierCount = 1;
        dependency.pImageMemoryBarriers = &barrier;
        vkCmdPipelineBarrier2(commands, &dependency);
    }

    static void WriteVertices(GpuVertex3D *out, std::span<const Vertex3D> vertices) {
        for (const Vertex3D &vertex : vertices) {
            *out++ = {vertex.position.x, vertex.position.y, vertex.position.z, vertex.normal.x, vertex.normal.y, vertex.normal.z,
                      vertex.u,          vertex.v,          vertex.color.r,    vertex.color.g,  vertex.color.b,  vertex.color.a};
        }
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
            frame.objects = MakeBuffer(kObjectBytes, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
            frame.mesh_data = MakeBuffer(kMeshDataBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        }
        vertex_module_ = Module(k_draw2d_vert, sizeof(k_draw2d_vert));
        mesh_module_ = Module(k_mesh_vert, sizeof(k_mesh_vert));
        fragment_module_ = Module(k_draw2d_frag, sizeof(k_draw2d_frag));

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
        VkPushConstantRange push = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(SurfaceConstants)};
        VkPipelineLayoutCreateInfo pipeline = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pipeline.setLayoutCount = 1;
        pipeline.pSetLayouts = &set_layout_;
        pipeline.pushConstantRangeCount = 1;
        pipeline.pPushConstantRanges = &push;
        Check(vkCreatePipelineLayout(device_, &pipeline, nullptr, &pipeline_layout_), "vkCreatePipelineLayout");
        push_descriptors_ = reinterpret_cast<PFN_vkCmdPushDescriptorSetKHR>(vkGetDeviceProcAddr(device_, "vkCmdPushDescriptorSetKHR"));

        last_frame_ = static_cast<TextureId>(Surface({.name = "last frame", .width = target_width_, .height = target_height_, .shares_scene_depth = true}));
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
        for (auto &[id, mesh] : meshes_) {
            DestroyBuffer(mesh.vertices);
            DestroyBuffer(mesh.indices);
        }
        DestroyImage(target_);
        vkDestroyImageView(device_, depth_view_, nullptr);
        vkDestroyImage(device_, depth_image_, nullptr);
        vkFreeMemory(device_, depth_memory_, nullptr);
        vkDestroyPipelineLayout(device_, pipeline_layout_, nullptr);
        vkDestroyDescriptorSetLayout(device_, set_layout_, nullptr);
        vkDestroyShaderModule(device_, vertex_module_, nullptr);
        vkDestroyShaderModule(device_, mesh_module_, nullptr);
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

    VkPipeline PipelineFor(const Material &material, bool lines, bool mesh) {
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
        rendering.pColorAttachmentFormats = &kColorFormat;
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

    // The window's pixels for a point of the 4:3 frame, as the frame sits centred at the window's height.
    float Scale() const { return std::min(static_cast<float>(target_height_) / kFrameHeight, static_cast<float>(target_width_) / kFrameWidth); }
    float OffsetX() const { return (static_cast<float>(target_width_) - kFrameWidth * Scale()) * 0.5f; }
    float OffsetY() const { return (static_cast<float>(target_height_) - kFrameHeight * Scale()) * 0.5f; }

    // What a layer does to a rectangle of the frame: Window carries edges on the frame's edge out to the target's, and what it samples
    // carries on with them, Cover stretches. Nothing declares a layer off the screen, so there the rectangle and its texture decide.
    void PlaceQuad(std::array<Vertex2D, 4> &quad, Layer2D layer, const Image *source) const {
        const Image &target = Drawing();
        if (!target.extends_x && !target.extends_y) {
            return;
        }
        float low_x = quad[0].x, high_x = quad[0].x, low_y = quad[0].y, high_y = quad[0].y;
        for (const Vertex2D &vertex : quad) {
            low_x = std::min(low_x, vertex.x);
            high_x = std::max(high_x, vertex.x);
            low_y = std::min(low_y, vertex.y);
            high_y = std::max(high_y, vertex.y);
        }
        std::array<const Vertex2D *, 4> at = {};
        const std::array<Vertex2D, 4>   before = quad;
        for (const Vertex2D &vertex : before) {
            if ((vertex.x != low_x && vertex.x != high_x) || (vertex.y != low_y && vertex.y != high_y)) {
                return;
            }
            at[(vertex.x == high_x ? 1u : 0u) + (vertex.y == high_y ? 2u : 0u)] = &vertex;
        }
        if (!(high_x > low_x) || !(high_y > low_y) || std::ranges::find(at, nullptr) != at.end()) {
            return;
        }
        const float frame_w = static_cast<float>(target.logical_width);
        const float frame_h = static_cast<float>(target.logical_height);
        const float left = -target.offset_x / target.scale_x;
        const float right = left + static_cast<float>(target.width) / target.scale_x;
        const float top = -target.offset_y / target.scale_y;
        const float bottom = top + static_cast<float>(target.height) / target.scale_y;
        const bool  plain = source != nullptr && !source->extends_x && !source->extends_y;
        if (target.surface) {
            const bool covers = low_x <= 0.0f && high_x >= frame_w && low_y <= 0.0f && high_y >= frame_h;
            layer = !plain ? Layer2D::Window : covers ? Layer2D::Cover : Layer2D::Ui;
        }
        if (layer == Layer2D::Cover) {
            for (Vertex2D &vertex : quad) {
                if (target.extends_x) {
                    vertex.x = left + (vertex.x - low_x) / (high_x - low_x) * (right - left);
                }
                if (target.extends_y) {
                    vertex.y = top + (vertex.y - low_y) / (high_y - low_y) * (bottom - top);
                }
            }
        } else if (layer == Layer2D::Window) {
            const bool along_x = target.extends_x && (source == nullptr || source->extends_x);
            const bool along_y = target.extends_y && (source == nullptr || source->extends_y);
            for (Vertex2D &vertex : quad) {
                if (along_x && vertex.x == low_x && low_x <= 0.0f && high_x > 0.0f) {
                    vertex.x = std::min(vertex.x, left);
                }
                if (along_x && vertex.x == high_x && high_x >= frame_w && low_x < frame_w) {
                    vertex.x = std::max(vertex.x, right);
                }
                if (along_y && vertex.y == low_y && low_y <= 0.0f && high_y > 0.0f) {
                    vertex.y = std::min(vertex.y, top);
                }
                if (along_y && vertex.y == high_y && high_y >= frame_h && low_y < frame_h) {
                    vertex.y = std::max(vertex.y, bottom);
                }
                const float tx = (vertex.x - low_x) / (high_x - low_x);
                const float ty = (vertex.y - low_y) / (high_y - low_y);
                const auto  across = [&](float a, float b, float c, float d) { return (a * (1.0f - tx) + b * tx) * (1.0f - ty) + (c * (1.0f - tx) + d * tx) * ty; };
                vertex.u = across(at[0]->u, at[1]->u, at[2]->u, at[3]->u);
                vertex.v = across(at[0]->v, at[1]->v, at[2]->v, at[3]->v);
            }
        }
    }

    GpuVertex ToGpu(const Vertex2D &vertex, const Image &source, bool textured, const Anchor &anchor) const {
        const Image &target = Drawing();
        // An anchored draw keeps its distance from the window's edge rather than the frame's.
        const float x = vertex.x * target.scale_x + target.offset_x + (target.surface ? 0.0f : static_cast<float>(anchor.x) * target.offset_x);
        const float y = vertex.y * target.scale_y + target.offset_y + (target.surface ? 0.0f : static_cast<float>(anchor.y) * target.offset_y);
        const float u = textured ? (vertex.u * source.scale_x + source.offset_x) / static_cast<float>(source.width) : 0.0f;
        const float v = textured ? (vertex.v * source.scale_y + source.offset_y) / static_cast<float>(source.height) : 0.0f;
        return {x / static_cast<float>(target.width) * 2.0f - 1.0f,
                y / static_cast<float>(target.height) * 2.0f - 1.0f,
                vertex.depth,
                u,
                v,
                vertex.color.r,
                vertex.color.g,
                vertex.color.b,
                vertex.color.a,
                vertex.fog};
    }

    void BindSurface(Frame &frame, const Material &material, bool textured, const Image &image, VkDescriptorBufferInfo *object = nullptr) {
        const Image &drawing = Drawing();
        VkRect2D     scissor = {{0, 0}, {drawing.width, drawing.height}};
        if (material.clip && std::isfinite(material.clip->w) && std::isfinite(material.clip->h)) {
            const float x = material.clip->x * drawing.scale_x + drawing.offset_x;
            const float y = material.clip->y * drawing.scale_y + drawing.offset_y;
            const float right = x + material.clip->w * drawing.scale_x;
            const float bottom = y + material.clip->h * drawing.scale_y;
            // A clip that reaches the frame's edge reaches the window's.
            const bool to_left = drawing.extends_x && material.clip->x <= 0.0f;
            const bool to_right = drawing.extends_x && material.clip->x + material.clip->w >= static_cast<float>(drawing.logical_width);
            const bool to_top = drawing.extends_y && material.clip->y <= 0.0f;
            const bool to_bottom = drawing.extends_y && material.clip->y + material.clip->h >= static_cast<float>(drawing.logical_height);
            const std::int32_t px = to_left ? 0 : std::max(0, static_cast<std::int32_t>(std::lround(x)));
            const std::int32_t py = to_top ? 0 : std::max(0, static_cast<std::int32_t>(std::lround(y)));
            const std::int32_t pr = to_right ? static_cast<std::int32_t>(drawing.width) : std::min(static_cast<std::int32_t>(drawing.width), static_cast<std::int32_t>(std::lround(right)));
            const std::int32_t pb = to_bottom ? static_cast<std::int32_t>(drawing.height) : std::min(static_cast<std::int32_t>(drawing.height), static_cast<std::int32_t>(std::lround(bottom)));
            scissor = {{px, py}, {static_cast<std::uint32_t>(std::max(0, pr - px)), static_cast<std::uint32_t>(std::max(0, pb - py))}};
        }
        vkCmdSetScissor(frame.commands, 0, 1, &scissor);
        const float factor[4] = {material.blend_factor, material.blend_factor, material.blend_factor, material.blend_factor};
        vkCmdSetBlendConstants(frame.commands, factor);

        VkDescriptorImageInfo descriptor = {SamplerFor(material), image.view, image.surface ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        std::array<VkWriteDescriptorSet, 2> writes = {};
        writes[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[0].descriptorCount = 1;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[0].pImageInfo = &descriptor;
        writes[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[1].dstBinding = 1;
        writes[1].descriptorCount = 1;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[1].pBufferInfo = object;
        push_descriptors_(frame.commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_, 0, object != nullptr ? 2 : 1, writes.data());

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
    }

    void RecordMesh(const MeshDraw &draw, VkBuffer vertices, VkDeviceSize vertex_offset, VkBuffer indices, VkDeviceSize index_offset) {
        Frame &frame = frames_[frame_index_];
        if (draw.index_count == 0 || object_used_ + kObjectStride > kObjectBytes) {
            return;
        }
        const Material &material = draw.material;
        const auto      found = textures_.find(material.albedo);
        const bool      textured = found != textures_.end();
        const Image    &image = textured ? found->second : textures_.at(white_);
        EnsureRendering();

        ObjectConstants object = {};
        const Mat4      mvp = Multiply(Multiply(Multiply(Multiply(camera_.projection, camera_.view), draw.projection), draw.transform), draw.local);
        std::memcpy(object.mvp, mvp.data(), sizeof(object.mvp));
        for (std::size_t axis = 0; axis < 3; axis++) {
            // The object's axes at unit length: its normals turn with it, whatever its scale.
            const float *column = draw.transform.data() + axis * 4;
            const float  length2 = column[0] * column[0] + column[1] * column[1] + column[2] * column[2];
            const float  inverse = length2 > 0.0f ? 1.0f / std::sqrt(length2) : 0.0f;
            for (std::size_t row = 0; row < 3; row++) {
                object.normal_axes[axis][row] = column[row] * inverse;
            }
        }
        const Lighting &lighting = draw.lighting;
        for (std::size_t i = 0; i < kMaxDirectionalLights; i++) {
            const DirectionalLight &light = lighting.lights[i];
            object.light_direction[i][0] = light.direction.x;
            object.light_direction[i][1] = light.direction.y;
            object.light_direction[i][2] = light.direction.z;
            object.light_color[i][0] = light.color.r;
            object.light_color[i][1] = light.color.g;
            object.light_color[i][2] = light.color.b;
        }
        object.light_count = static_cast<std::uint32_t>(lighting.light_count);
        const auto put = [](float *to, const Color &color, float alpha) {
            to[0] = color.r;
            to[1] = color.g;
            to[2] = color.b;
            to[3] = alpha;
        };
        put(object.ambient, lighting.ambient, 1.0f);
        put(object.tint, material.tint, draw.opacity);
        put(object.ambient_tint, draw.ambient_tint, 1.0f);
        object.fog[0] = lighting.fog.offset;
        object.fog[1] = lighting.fog.scale;
        object.fog[2] = lighting.fog.minimum;
        object.fog[3] = lighting.fog.maximum;
        std::copy(draw.world_u.begin(), draw.world_u.end(), object.world_u);
        std::copy(draw.world_v.begin(), draw.world_v.end(), object.world_v);
        object.pixel[0] = 2.0f * Drawing().scale_x / static_cast<float>(Drawing().width) / 16.0f;
        object.pixel[1] = 2.0f * Drawing().scale_y / static_cast<float>(Drawing().height) / 16.0f;
        object.flags = (material.lit ? kObjectLit : 0u) | (draw.vertex_colors ? kObjectVertexColors : 0u) | (material.fogged ? kObjectFogged : 0u) |
                       (textured ? kObjectTextured : 0u) | (draw.uv_source == UvSource::Screen ? kObjectScreenUv : 0u) |
                       (draw.uv_source == UvSource::World ? kObjectWorldUv : 0u);
        std::memcpy(static_cast<std::uint8_t *>(frame.objects.mapped) + object_used_, &object, sizeof(object));
        VkDescriptorBufferInfo binding = {frame.objects.buffer, object_used_, sizeof(ObjectConstants)};
        object_used_ += kObjectStride;

        vkCmdBindPipeline(frame.commands, VK_PIPELINE_BIND_POINT_GRAPHICS, PipelineFor(material, false, true));
        vkCmdBindVertexBuffers(frame.commands, 0, 1, &vertices, &vertex_offset);
        vkCmdBindIndexBuffer(frame.commands, indices, index_offset, VK_INDEX_TYPE_UINT32);
        BindSurface(frame, material, textured, image, &binding);
        vkCmdDrawIndexed(frame.commands, draw.index_count, 1, draw.first_index, 0, 0);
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
        EnsureRendering();
        const bool         lines = draw.primitive == Primitive2D::Lines || draw.primitive == Primitive2D::LineStrip;
        std::vector<GpuVertex> out;
        out.reserve(draw.vertices.size() * 2);
        const auto add = [&](const Vertex2D &vertex) { out.push_back(ToGpu(vertex, image, textured, draw.anchor)); };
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
                if (v.size() == 4 && (Drawing().surface || (draw.layer != Layer2D::World && draw.layer != Layer2D::Ui))) {
                    // A strip of four is a rectangle, with its corners in strip order.
                    std::array<Vertex2D, 4> quad = {v[0], v[1], v[3], v[2]};
                    PlaceQuad(quad, draw.layer, textured ? &image : nullptr);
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
                    PlaceQuad(quad, draw.layer, textured ? &image : nullptr);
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

        vkCmdBindPipeline(frame.commands, VK_PIPELINE_BIND_POINT_GRAPHICS, PipelineFor(material, lines, false));
        vkCmdBindVertexBuffers(frame.commands, 0, 1, &frame.vertices.buffer, &vertex_used_);
        vertex_used_ += bytes;

        BindSurface(frame, material, textured, image);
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

    using PipelineKey = std::tuple<Blend, bool, bool, bool, DepthTest, bool, Cull, ShadowVolume>;
    using SamplerKey = std::tuple<Filter, Wrap, Wrap>;
    std::uint32_t                         target_width_ = 0;
    std::uint32_t                         target_height_ = 0;
    Image                                 target_;
    VkDeviceSize                          vertex_used_ = 0;
    VkDeviceSize                          object_used_ = 0;
    VkDeviceSize                          mesh_data_used_ = 0;
    VkImage                               depth_image_ = VK_NULL_HANDLE;
    VkDeviceMemory                        depth_memory_ = VK_NULL_HANDLE;
    VkImageView                           depth_view_ = VK_NULL_HANDLE;
    TextureId                             drawing_to_ = TextureId::None;
    TextureId                             last_frame_ = TextureId::None;
    bool                                  rendering_ = false;
    bool                                  first_pass_ = true;
    VkShaderModule                        mesh_module_ = VK_NULL_HANDLE;
    Camera                                camera_;
    std::map<MeshId, Mesh>                meshes_;
    std::uint32_t                         next_mesh_ = 0;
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
