#pragma once

#include <vulkan/vulkan.h>

#include "vk_mem_alloc.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "noktus/vulkan_renderer.hpp"
#include "placement.hpp"

namespace noktus {

constexpr VkFormat           kColorFormat = VK_FORMAT_R8G8B8A8_UNORM; // textures
constexpr VkFormat           kSceneFormat = VK_FORMAT_R16G16B16A16_SFLOAT; // whatever's drawn on
constexpr VkFormat           kReadFormat = VK_FORMAT_R8G8B8A8_UNORM; // pictures read back, whatever the scene is held in: four bytes a pixel
constexpr VkFormat           kDepthFormat = VK_FORMAT_D32_SFLOAT_S8_UINT;
constexpr VkFormat           kShadowFormat = VK_FORMAT_D32_SFLOAT; // the sun's shadow map: depth alone
constexpr std::uint32_t      kMostCascades = 3;
constexpr VkImageAspectFlags kDepthAspects = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;

/** A depth image of several layers, one for each of the sun's cascades: sampled whole, drawn into a layer at a time. */
// A cube map of linear light, written by a compute shader face by face and sampled by direction.
struct EnvironmentMap {
    VkImage       image = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
    VkImageView   cube = VK_NULL_HANDLE;  // to sample
    VkImageView   faces = VK_NULL_HANDLE; // its six faces as layers, to write
    std::uint32_t size = 0;
};

struct ShadowMap {
    VkImage                                  image = VK_NULL_HANDLE;
    VmaAllocation                            allocation = VK_NULL_HANDLE;
    VkImageView                              array = VK_NULL_HANDLE; // every layer, to sample
    std::array<VkImageView, kMostCascades>   layers{};               // each alone, to draw into
    std::uint32_t                            size = 0;
    std::uint32_t                            count = 0;
};

struct Buffer {
    VkBuffer      buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
    void         *mapped = nullptr;
};

struct Image : Placement {
    VkImage        image = VK_NULL_HANDLE;
    VmaAllocation  allocation = VK_NULL_HANDLE;
    VkImageView    view = VK_NULL_HANDLE;
    std::uint32_t  levels = 1;
    bool           has_alpha = true;
    bool           compressed = false; // in blocks (BC4, BC5): never cleared, copied or drawn to, only uploaded whole blocks
    // Surfaces stay in one layout, so they can be drawn to and read from in order within a tick.
    bool           surface = false;
    VkImage        depth = VK_NULL_HANDLE;
    VmaAllocation  depth_allocation = VK_NULL_HANDLE;
    VkImageView    depth_view = VK_NULL_HANDLE;
    // A surface wanting depth of its own, not made yet: nothing drawn on it so far has tested or written depth, and passes on it have none attached.
    bool           depth_deferred = false;
};

void Check(VkResult result, const char *call);

void Barrier(VkCommandBuffer commands, VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access,
             VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access, std::uint32_t levels = 1, VkImageAspectFlags aspects = VK_IMAGE_ASPECT_COLOR_BIT);

/** A frame that reached the display, on the clock frames are timed on, in nanoseconds. 0 is a time that isn't known. */
struct ShownFrame {
    std::uint64_t target = 0;
    std::uint64_t ready = 0;
    std::uint64_t shown = 0;
};

/** Reports a swapchain holds until they're taken. Frames beyond that don't ask for one: asking with none free fails the present. */
constexpr std::uint32_t kPresentReports = 64;

/** Chained onto a present by TimePresent. */
struct TimedPresent {
    VkPresentId2KHR         id = {VK_STRUCTURE_TYPE_PRESENT_ID_2_KHR};
    VkPresentTimingInfoEXT  timing = {VK_STRUCTURE_TYPE_PRESENT_TIMING_INFO_EXT};
    VkPresentTimingsInfoEXT timings = {VK_STRUCTURE_TYPE_PRESENT_TIMINGS_INFO_EXT};
};

/** How bright HDR is, in nits. */
struct HdrBrightness {
    float paper_white = 0.0f;
    float peak = 0.0f;
    bool  operator==(const HdrBrightness &) const = default;
};

/** What's asked for, kept to what can be shown: paper white can't pass the peak, and neither can go under a nit. */
HdrBrightness HeldBrightness(float paper_white, float peak);

/** What a display that tone maps is told about HDR10 from here. */
VkHdrMetadataEXT MakeHdrMetadata(HdrBrightness brightness);

/** The best of what a window offers for this output: the one asked for, then what it falls back to. */
VkSurfaceFormatKHR ChooseSurfaceFormat(std::span<const VkSurfaceFormatKHR> offered, DisplayOutput output);

/** The GPU's timestamp counter, and the host's clock read in the same call where it can be. */
struct GpuClockReading {
    std::uint64_t ticks = 0;     /**< In the GPU's ticks (TimestampPeriod). */
    double        host = 0.0;    /**< Seconds on the host's clock the game's own runs on (steady_clock), or 0 where it wasn't read with it. */
    double        deviation = 0.0; /**< Seconds the two readings may lie apart, as the driver says. */
};

/** The Vulkan device and what hangs off it: start-up, memory and the swapchain. Knows nothing of ticks or draws. */
class Gpu {
public:
    explicit Gpu(const VulkanHost &host);
    ~Gpu();
    Gpu(const Gpu &) = delete;
    Gpu &operator=(const Gpu &) = delete;

    VkDevice                        Device() const { return device_; }
    VkPhysicalDevice                Physical() const { return physical_; }
    VkQueue                         Queue() const { return queue_; }
    VkCommandPool                   Pool() const { return pool_; }
    const std::string              &Name() const { return device_name_; }
    VkPhysicalDeviceType            Type() const { return device_type_; }
    const VkSwapchainKHR           &Swapchain() const { return swapchain_; }
    VkExtent2D                      Extent() const { return extent_; }
    bool                            CanBlitDepth() const { return can_blit_depth_; }
    bool                            CanWaitForPresent() const { return wait_for_present_ != nullptr; }
    /** Whether frames go to this swapchain with the time they should be seen, and say afterwards when they were. Nothing can wait for one of its frames. */
    bool                            TimesPresents() const { return times_presents_.load(); }
    /** A fixed refresh's length in seconds, 0 if the display hasn't said yet, and nothing if it isn't fixed. */
    std::optional<double>           FixedRefresh() const;
    /** The clock frames are timed on, in nanoseconds, or 0 if it can't be read. */
    std::uint64_t                   PresentClock() const;
    /** Whether the GPU's timestamp counter can be read now, to place its timestamps on the host's clock. */
    bool                            ReadsGpuClock() const { return reads_gpu_clock_; }
    /** The GPU's timestamp counter now, in its own ticks (TimestampPeriod), and where it can be read in the same call, the host's clock with it, or nothing if it can't be read. */
    std::optional<GpuClockReading>  GpuClock() const;
    /** Frames that have reached the display since the last call, oldest first. False if the display's timing has changed. Clock lost says the clock frames are timed on no longer applies. */
    bool                            TakeShown(std::vector<ShownFrame> *frames, bool *clock_lost);
    /** What a present needs, to be aimed at this time on the clock, 0 being the next refresh, and to report back if asked. */
    void                            TimePresent(TimedPresent *timed, const std::uint64_t *id, std::uint64_t target, bool report) const;
    /** Makes the swapchain again without timing frames. For good if the display can't work that way; otherwise the next swapchain made for any other reason tries again. */
    void                            StopTimingPresents(bool for_good);
    /** Whether each frame waits its turn at a refresh, so that waiting for one to be shown means something. */
    bool                            HoldsFrames() const { return holds_frames_.load(); }
    /** The most samples a sampler can take, or 0 if it can't filter that way at all. */
    int                             MostAnisotropy() const { return most_anisotropy_; }
    bool                            CompressedTextures() const { return compressed_textures_; } /**< BC formats sampled as they are. */
    /** Whether attachments can blend each their own way, as drawing motion beside the scene needs. */
    bool                            IndependentBlend() const { return independent_blend_; }
    /** Whether a pass can have no depth attached and still use pipelines made for depth: depth tests pass and nothing's written. */
    bool                            RendersWithoutDepth() const { return renders_without_depth_; }
    /** Whether a vertex shader can clip its triangles at a plane of its own (a caster's MeshDraw::cast_height). */
    bool                            ClipDistance() const { return clip_distance_; }
    /** The widest a line can be drawn: 1 without wide lines. */
    float                           WidestLine() const { return widest_line_; }
    /** Whether depth images can be sampled (their depth alone, through DepthReadView), for TAA's nearest motion. */
    bool                            DepthReadable() const;
    /** A view of a depth image's depth alone, for sampling. Only with DepthReadable. */
    VkImageView                     DepthReadView(VkImage image) const;
    /** How many bits of the queue's timestamps count, 0 when it can't time its work. */
    std::uint32_t                   TimestampBits() const { return timestamp_bits_; }
    /** Nanoseconds a timestamp counts. */
    float                           TimestampPeriod() const { return timestamp_period_; }
    /** Waits for the frame presented with this id to reach the display. VK_TIMEOUT if it hasn't. */
    VkResult                        WaitForPresent(std::uint64_t id, std::uint64_t timeout_nanoseconds) const;
    const std::vector<VkImage>     &Images() const { return images_; }
    const std::vector<VkImageView> &ImageViews() const { return image_views_; }
    VkFormat                        ImageFormat() const { return image_format_; }
    VkColorSpaceKHR                 ImageColorSpace() const { return image_color_space_; }
    const std::vector<VkSemaphore> &Rendered() const { return rendered_; }

    /**
     * Where a buffer the CPU maps lives. Staging, short-lived, the CPU writing it once: system memory where the GPU has any it can map apart from
     * its own. Shared, kept and read by the GPU (meshes, skinned and morphed vertices, a frame's constants and uploads): the GPU's own memory
     * where the CPU can write it (resizable BAR, and the small window without it), within the budget the driver gives, else system memory.
     * Readback, the CPU reading what the GPU wrote: system memory the CPU caches, as reading the GPU's own across the bus is very slow. Device,
     * what the GPU alone writes and reads, or the CPU fills by a copy (meshes): the GPU's own memory, unmapped, whatever the card offers the CPU.
     */
    enum class Placement : std::uint8_t { Staging, Shared, Readback, Device };
    Buffer MakeBuffer(VkDeviceSize size, VkBufferUsageFlags usage, Placement placement = Placement::Staging) const;
    void   DestroyBuffer(Buffer &buffer) const;
    Image  MakeImage(std::uint32_t width, std::uint32_t height, std::uint32_t levels, VkImageUsageFlags usage, VkFormat format = kColorFormat) const;
    void   DestroyImage(Image &image) const;
    void   MakeDepth(std::uint32_t width, std::uint32_t height, VkImage *image, VmaAllocation *allocation, VkImageView *view) const;
    /** Destroys what MakeDepth made, and nulls it. */
    void   DestroyDepth(VkImage *image, VmaAllocation *allocation, VkImageView *view) const;
    /** A shadow map of this many layers, each size by size. */
    ShadowMap MakeShadowMap(std::uint32_t size, std::uint32_t layers) const;
    EnvironmentMap MakeEnvironmentMap(std::uint32_t size) const;
    void           DestroyEnvironmentMap(EnvironmentMap &map) const;
    /** Destroys what MakeShadowMap made, and empties it. */
    void      DestroyShadowMap(ShadowMap &map) const;
    /** The GPU's own memory: its size, and what the system lets this process have of it now and what it has, both 0 if the driver can't say. */
    struct HeapRoom {
        VkDeviceSize size = 0;
        VkDeviceSize budget = 0;
        VkDeviceSize usage = 0;
    };
    HeapRoom Room() const;
    /** What's held now, and the most since the last call, which starts the count of most again. */
    GpuMemory TakeMemoryInUse() const;

    /** Records and runs commands, and waits for them. */
    void OneShot(const std::function<void(VkCommandBuffer)> &record);

    /** Shows a frame. It may block for a refresh, so it can't share a lock with everything else, and OneShot is what could reach the queue meanwhile: anything a load makes many of can't use that. */
    VkResult Present(const VkPresentInfoKHR &present);

    /** Makes the swapchain for the window as it is now. A window with no size, as when minimised, has none to show on until this is called again. */
    void CreateSwapchain();

    /** Makes the swapchain again to show frames this way. */
    void SetPresentMode(PresentMode mode);
    PresentMode WantedPresentMode() const { return present_mode_; }
    /** Makes the swapchain again to send the window this. */
    void SetDisplayOutput(DisplayOutput output);
    DisplayOutput WantedDisplayOutput() const { return display_output_; }
    /** Tells the display about this brightness, where it can be told. */
    void SetHdrBrightness(HdrBrightness brightness);
    HdrBrightness WantedHdrBrightness() const { return hdr_brightness_; }
    bool SendsHdrMetadata() const { return set_hdr_metadata_ != nullptr; }
    /** Every format and colour space the window offers, in words, for reports. */
    std::string OfferedFormats() const;
    bool CanShow() const { return can_show_; }
    /** Whether there's a window at all, whether or not it can be shown on just now. */
    bool HasWindow() const { return surface_ != VK_NULL_HANDLE; }
    std::uint32_t LargestImage() const { return largest_image_; }

private:
    std::uint32_t      MemoryType(std::uint32_t allowed, VkMemoryPropertyFlags wanted) const;
    VmaAllocation      MakeImageMemory(const VkImageCreateInfo &info, VkImage *image) const;
    void               Held(VmaAllocation allocation) const;
    void               Released(VmaAllocation allocation) const;
    [[noreturn]] void  OutOfMemory(VkResult result, VkDeviceSize size, bool device) const;
    std::uint32_t      HostTypes() const;
    void               CreateInstance();
    bool               CanTimePresents();
    bool               ChooseTimeDomain();
    bool               QueueThatPresents(VkPhysicalDevice device, std::uint32_t *family) const;
    static bool        AnyGraphicsQueue(VkPhysicalDevice device, std::uint32_t *family);
    void               PickDevice();
    void               CreateDevice();
    std::vector<VkSurfaceFormatKHR> SurfaceFormats() const;
    VkSurfaceFormatKHR PickFormat() const;
    void               SendHdrMetadata() const;
    void               DestroySwapchain();
    VkPresentModeKHR   PickPresentMode() const;

    VulkanHost               host_;
    VkInstance               instance_ = VK_NULL_HANDLE;
    VkSurfaceKHR             surface_ = VK_NULL_HANDLE;
    VkPhysicalDevice         physical_ = VK_NULL_HANDLE;
    std::uint32_t            queue_family_ = 0;
    VkDevice                 device_ = VK_NULL_HANDLE;
    VkQueue                  queue_ = VK_NULL_HANDLE;
    std::mutex               queue_lock_; // between Present and OneShot, the only two that can use the queue at once
    VkCommandPool            pool_ = VK_NULL_HANDLE;
    VkSwapchainKHR           swapchain_ = VK_NULL_HANDLE;
    VkExtent2D               extent_ = {};
    std::vector<VkImage>     images_;
    std::vector<VkImageView> image_views_;
    VkFormat                 image_format_ = VK_FORMAT_UNDEFINED;
    VkColorSpaceKHR          image_color_space_ = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    std::vector<VkSemaphore> rendered_;
    std::string              device_name_;
    VkPhysicalDeviceType     device_type_ = VK_PHYSICAL_DEVICE_TYPE_OTHER;
    VmaAllocator             allocator_ = VK_NULL_HANDLE;
    struct HeldMemory {
        VkDeviceSize size = 0;
        bool         device = false;
    };
    mutable std::mutex                                     memory_lock_;
    mutable std::unordered_map<VmaAllocation, HeldMemory>  held_;
    mutable GpuMemory                                      in_use_;
    bool                     can_blit_depth_ = false;
    bool                     knows_budget_ = false;
    bool                     renders_without_depth_ = false;
    VkPhysicalDeviceMemoryProperties memory_properties_ = {};
    bool                     can_show_ = false;
    std::uint32_t            largest_image_ = 4096;
    PFN_vkWaitForPresentKHR  wait_for_present_ = nullptr;
    bool                     can_time_presents_ = false;
    std::atomic<bool>        times_presents_ = false;
    std::uint64_t            present_domain_ = 0;
    VkTimeDomainKHR          present_clock_ = VK_TIME_DOMAIN_DEVICE_KHR;
    VkPresentStageFlagsEXT   shown_stage_ = 0;
    bool                     skip_timing_ = false;
    std::optional<std::uint64_t> timing_counter_;
    PFN_vkSetSwapchainPresentTimingQueueSizeEXT set_timing_queue_size_ = nullptr;
    PFN_vkGetSwapchainTimingPropertiesEXT       get_timing_properties_ = nullptr;
    PFN_vkGetSwapchainTimeDomainPropertiesEXT   get_time_domains_ = nullptr;
    PFN_vkGetPastPresentationTimingEXT          get_past_timing_ = nullptr;
    PFN_vkGetCalibratedTimestampsKHR            get_calibrated_timestamps_ = nullptr;
    bool                                        reads_gpu_clock_ = false;
    bool                                        host_domain_readable_ = false;
    VkTimeDomainKHR                             host_domain_ = VK_TIME_DOMAIN_DEVICE_KHR;
    double                                      host_tick_ = 0.0; // seconds a tick of the host's clock lasts
    PresentMode              present_mode_ = PresentMode::VSync;
    DisplayOutput            display_output_ = DisplayOutput::Sdr;
    HdrBrightness            hdr_brightness_;
    PFN_vkSetHdrMetadataEXT  set_hdr_metadata_ = nullptr;
    std::atomic<bool>        holds_frames_ = true;
    int                      most_anisotropy_ = 0;
    bool                     compressed_textures_ = false;
    bool                     independent_blend_ = false;
    bool                     clip_distance_ = false;
    float                    widest_line_ = 1.0f;
    std::uint32_t            timestamp_bits_ = 0;
    float                    timestamp_period_ = 0.0f;
};

} // namespace noktus
