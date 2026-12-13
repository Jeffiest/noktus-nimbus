#include <complex>
#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <bit>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <format>
#include <functional>
#include <map>
#include <mutex>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#include "classes.hpp"
#include "motion.hpp"
#include "order.hpp"
#include "steps.hpp"
#include "noktus/vulkan_renderer.hpp"
#include "pacing.hpp"
#include "placement.hpp"
#include "tick.hpp"
#include "vulkan/fsr.hpp"
#include "vulkan/gpu.hpp"
#include "vulkan/pipelines.hpp"

#include "AreaTex.h"
#include "SearchTex.h"
#include "workers.hpp"

namespace noktus {

namespace {

// Whether colour textures that come with one level are given a whole chain (Image::auto_mips); DC_NOKTUS_MIPS=0 leaves them as they come.
// Whether cutout meshes keep their coverage at a distance (kKeepCoverage); DC_NOKTUS_COVERAGE=0 lets them thin, for comparing.
bool CoverageOn() {
    static const bool on = [] {
        const char *value = std::getenv("DC_NOKTUS_COVERAGE");
        return value == nullptr || std::string_view(value) != "0";
    }();
    return on;
}

// Whether foliage's cut-outs are drawn as depth first and lit after against it (the play loop's pre-pass); DC_NOKTUS_PREPASS=0 draws them as
// they come, for comparing.
bool PrepassOn() {
    static const bool on = [] {
        const char *value = std::getenv("DC_NOKTUS_PREPASS");
        return value == nullptr || std::string_view(value) != "0";
    }();
    return on;
}

bool MipsOn() {
    static const bool on = [] {
        const char *value = std::getenv("DC_NOKTUS_MIPS");
        return value == nullptr || std::string_view(value) != "0";
    }();
    return on;
}

// One BC4 block's sixteen values (BC5 is two of them, red then green): two ends, then three bits a texel picking one of the eight they give.
std::array<std::uint8_t, 16> UnpackBc4(const std::uint8_t *block) {
    std::array<int, 8> values = {block[0], block[1]};
    if (values[0] > values[1]) {
        for (int i = 1; i < 7; i++) {
            values[i + 1] = ((7 - i) * values[0] + i * values[1] + 3) / 7;
        }
    } else {
        for (int i = 1; i < 5; i++) {
            values[i + 1] = ((5 - i) * values[0] + i * values[1] + 2) / 5;
        }
        values[6] = 0;
        values[7] = 255;
    }
    std::uint64_t picks = 0;
    for (int i = 0; i < 6; i++) {
        picks |= static_cast<std::uint64_t>(block[2 + i]) << (8 * i);
    }
    std::array<std::uint8_t, 16> out{};
    for (int i = 0; i < 16; i++) {
        out[i] = static_cast<std::uint8_t>(values[(picks >> (3 * i)) & 7]);
    }
    return out;
}

// A compressed update unpacked to RGBA, for a GPU without BC formats: BC4 into red, BC5 into red and green, blue 0, alpha opaque.
std::vector<std::uint8_t> UnpackBlocks(TextureFormat format, std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> blocks) {
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(width) * height * 4, 0);
    const std::uint32_t       across = (width + 3) / 4;
    const std::size_t         block_bytes = format == TextureFormat::Bc4 ? 8 : 16;
    for (std::uint32_t by = 0; by < (height + 3) / 4; by++) {
        for (std::uint32_t bx = 0; bx < across; bx++) {
            const std::uint8_t                *block = blocks.data() + (static_cast<std::size_t>(by) * across + bx) * block_bytes;
            const std::array<std::uint8_t, 16> red = UnpackBc4(block);
            const std::array<std::uint8_t, 16> green = format == TextureFormat::Bc5 ? UnpackBc4(block + 8) : std::array<std::uint8_t, 16>{};
            for (std::uint32_t i = 0; i < 16; i++) {
                const std::uint32_t x = bx * 4 + i % 4;
                const std::uint32_t y = by * 4 + i / 4;
                if (x < width && y < height) {
                    std::uint8_t *texel = rgba.data() + (static_cast<std::size_t>(y) * width + x) * 4;
                    texel[0] = red[i];
                    texel[1] = green[i];
                    texel[3] = 255;
                }
            }
        }
    }
    return rgba;
}

constexpr std::uint32_t kFramesInFlight = 2;
// Timestamps a frame can write. The game's ticks change pass a dozen times at most; past this, later passes count towards the one before.
constexpr std::uint32_t kMostTimestamps = 128;
// What a span of a frame's GPU time counts towards, beside the passes.
constexpr VkClearDepthStencilValue kFrameDepthClear = {0.0f, 0}; // what a frame's depth starts as: reverse depth, so 0 is far
constexpr std::uint8_t  kShadowsSpan = 250; // the work before the scene's first pass, each its own
constexpr std::uint8_t  kOcclusionSpan = 251;
constexpr std::uint8_t  kReflectionSpan = 252;
constexpr std::uint8_t  kProbeSpan = 253;
constexpr std::uint8_t  kStarting = 254; // before the first pass, which takes it over
constexpr std::uint8_t  kFinishing = 255;

static_assert(static_cast<std::size_t>(Pass::Count) < kShadowsSpan);
// A frame whose work ends this close before the refresh it's meant for is counted late for it (FollowGpuEnds): the display needs some time after.
constexpr double kLateWithin = 0.001;
// The GPU's counter is read beside the host's clock this many frames apart (CalibrateGpuClock), and a reading counts only if the host's two readings around it
// are this close: the two clocks drift apart by far less than a frame in that time.
constexpr std::uint32_t kGpuClockEvery = 30;
constexpr double        kGpuClockReadWithin = 0.0002;
constexpr VkDeviceSize  kVertexBytes = 16u << 20;
constexpr std::size_t   kMostObjects = 16384;
constexpr VkDeviceSize  kObjectBytes = kObjectStride * kMostObjects;
static_assert(kMostCascades == 3, "PointLightHeader and lights.glsl hold three cascades");
constexpr VkDeviceSize  kUploadBytes = 32u << 20;
// Where a storage buffer's range starts within the uploads: no GPU asks more of its offsets (minStorageBufferOffsetAlignment).
constexpr VkDeviceSize  kStorageAlignment = 256;

// How long the render thread waits on the display at a stretch: it looks up between waits, since a game can be waiting on it, and gives up on a frame after the longest.
constexpr std::uint64_t kDisplayWait = 2'000'000;
constexpr double        kLongestDisplayWait = 0.05;
constexpr double        kFreeingPerFrame = 0.0005;
constexpr std::size_t   kMostUnused = 8192; // past this, memory matters more than the moment it takes
constexpr double        kLongestMeasuring = 0.5; // frames that aren't being reported can't hold off a limit for longer
constexpr double        kPlayingTooLong = 0.001; // longer, and when a frame was seen can't be told from when the wait ended
constexpr double        kFastestUntimedFrame = 0.004; // until the display has said anything: it soon does
constexpr double        kLongestTimingWait = 2.0;     // for a display to say anything, once it has frames: a change of mode can take a second
constexpr double        kClockReadingEvery = 1.0;
constexpr double        kSlowestClockReading = 0.0001;
constexpr double        kClockFollow = 0.1;
// A window that isn't being shown may never give an image back. A frame is skipped, not waited for.
constexpr std::uint64_t kAcquireWait = 5'000'000;
// Without display timing the swapchain is what sets the pace, so it has to be given longer than the slowest refresh.
constexpr std::uint64_t kAcquireWaitForPace = 50'000'000;

constexpr std::size_t kIntervalsKept = 1 << 16;

constexpr double kFastestFrame = 1.0 / 1000.0;
constexpr std::int32_t kDepthReadSide = 64;
constexpr std::size_t  kDepthReadBytes = static_cast<std::size_t>(kDepthReadSide) * kDepthReadSide * sizeof(float);

// The wind's shelter map (RenderShelter, Renderer::Shelter): 64 m across round the world's camera, half a metre a texel, from 40 m over the eye to
// 40 m under it. Round a place, what stands within kShelterSpread counts, from kShelterClearance over it (not the bush beside it) up to
// kShelterHighest (a cloud of leaves far up shelters nothing below). In metres (VulkanHost::world_units_per_metre).
constexpr std::uint32_t kShelterSize = 128;
constexpr float         kShelterReach = 32.0f;
constexpr float         kShelterAbove = 40.0f;
constexpr float         kShelterBelow = 40.0f;
constexpr float         kShelterSpread = 2.0f;
constexpr float         kShelterClearance = 0.5f;
constexpr float         kShelterHighest = 25.0f;
constexpr std::uint64_t kShelterTicks = 30;
// A wall's lee: out to five times its height over the place (counting 3 m at most), up to 85% of the wind taken.
constexpr float         kShelterLee = 5.0f;
constexpr float         kShelterLeeHeight = 3.0f;
constexpr float         kShelterUpwind = 0.85f;

// Ground grass (roadmap GENERATED_VEGETATION, slice 2), from two levels of a ground map round the world's camera (GroundLevel, ground_): every
// blade within kGrassWhole, then fewer and wider, so the field is as thick to see out to the far level's edge.
constexpr float         kGrassWhole = 11.0f; // past where the camera, behind and over the player, sees the ground round them
constexpr std::uint32_t kMostBlades = 32768;      // clumps of cards, beyond the blades
constexpr std::uint32_t kBladeVertices = 8;       // grass.comp's: a clump of two crossed cards
constexpr std::uint32_t kBladeIndices = 12;
constexpr std::uint32_t kMostThinBlades = 131072; // thin blades round the player, solid
constexpr std::uint32_t kThinVertices = 5;        // two at its foot, two at its middle, its tip
constexpr VkDeviceSize  kThinRecordBytes = 48;    // a thin blade's record (grass.comp, mesh.vert's Blade)
constexpr std::uint32_t kThinIndices = 9;
constexpr float         kGrassFull = 60.0f;       // metres round the player within which the blades are all there (the owner: always visible)
constexpr float         kGrassCameraFull = 11.0f; // and round the camera, where there's no player (Georama grows none: world::grass)
constexpr float         kGrassHandOver = 24.0f;   // metres beyond, over which blades leave one by one and cards come in
// Where the grass is pressed aside (trail.comp): a map 32 m across round the player at 12.5 cm a texel, easing back with this time constant.
constexpr std::uint32_t kTrailSize = 256;
constexpr float         kTrailReach = 16.0f;
constexpr float         kTrailEase = 0.6f;       // seconds
constexpr std::size_t   kMostPushes = 128;
constexpr float         kGrassReachUp = 0.45f;  // metres over the ground grass reaches, for what presses it
constexpr float         kGrassRoughness = 0.7f;  // the blades' surface and how much of a highlight they take (MeshDraw::roughness,
constexpr float         kGrassSpecular = 0.25f;  // specular): a soft sheen, never washing them white at a grazing look
constexpr std::uint32_t kGrassPictureSize = 256;

// The grass clump's picture: thin blades of different heights, each curving a little, tapering to its tip, darker at its foot and lighter and
// yellower towards its tip, on clear texels; a multiplier of the ground's colour (the blades' vertices carry it). Made here, the project's own,
// the same every time.
// The wind's gusts (grass.comp): a field of how much stronger or weaker than its mean the wind blows, 256 m square, tiling, a metre a texel, made
// as wind engineers make synthetic turbulence: random phases under a von Karman spectrum, eddies of every size to kGustScale and few larger,
// brought to the ground by an inverse Fourier transform. Carried across the world by the mean wind (Taylor's frozen turbulence), it makes
// gust fronts that sweep the field with lulls between, never a repeating beat. In red, 0.5 the mean, a step of 1/6 one standard deviation.
constexpr std::uint32_t kGustSize = 256;
constexpr float         kGustScale = 25.0f; // metres: the turbulence's length scale
constexpr float         kGustCarry = 7.0f;  // metres a second gusts are carried at, in the game's default wind (0.4)

void Fourier(std::vector<std::complex<float>> &line, bool inverse) {
    const std::size_t n = line.size();
    for (std::size_t i = 1, j = 0; i < n; i++) {
        std::size_t bit = n >> 1;
        for (; (j & bit) != 0; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            std::swap(line[i], line[j]);
        }
    }
    for (std::size_t length = 2; length <= n; length <<= 1) {
        const float               angle = (inverse ? 2.0f : -2.0f) * std::numbers::pi_v<float> / static_cast<float>(length);
        const std::complex<float> step(std::cos(angle), std::sin(angle));
        for (std::size_t i = 0; i < n; i += length) {
            std::complex<float> turn(1.0f, 0.0f);
            for (std::size_t k = 0; k < length / 2; k++) {
                const std::complex<float> a = line[i + k];
                const std::complex<float> b = line[i + k + length / 2] * turn;
                line[i + k] = a + b;
                line[i + k + length / 2] = a - b;
                turn *= step;
            }
        }
    }
}

std::vector<std::uint8_t> GustField() {
    constexpr std::size_t n = kGustSize;
    std::vector<std::complex<float>> field(n * n);
    std::uint32_t state = 0xBB67AE85u;
    const auto    next = [&state] {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return static_cast<float>(state & 0xFFFFFF) / 16777216.0f;
    };
    for (std::size_t y = 0; y < n; y++) {
        for (std::size_t x = 0; x < n; x++) {
            const float kx = 2.0f * std::numbers::pi_v<float> * static_cast<float>(x <= n / 2 ? static_cast<int>(x) : static_cast<int>(x) - static_cast<int>(n)) / static_cast<float>(n);
            const float ky = 2.0f * std::numbers::pi_v<float> * static_cast<float>(y <= n / 2 ? static_cast<int>(y) : static_cast<int>(y) - static_cast<int>(n)) / static_cast<float>(n);
            const float k = std::sqrt(kx * kx + ky * ky);
            // The von Karman spectrum's amplitude (the square root of its power, (1 + (kL)^2)^(-11/6)); nothing of the mean, nor of eddies under 4 m.
            const float amplitude = k <= 0.0f || k > 2.0f * std::numbers::pi_v<float> / 4.0f ? 0.0f : std::pow(1.0f + k * k * kGustScale * kGustScale, -11.0f / 12.0f);
            const float phase = 2.0f * std::numbers::pi_v<float> * next();
            field[y * n + x] = std::polar(amplitude, phase);
        }
    }
    std::vector<std::complex<float>> line(n);
    for (int pass = 0; pass < 2; pass++) {
        for (std::size_t a = 0; a < n; a++) {
            for (std::size_t b = 0; b < n; b++) {
                line[b] = pass == 0 ? field[a * n + b] : field[b * n + a];
            }
            Fourier(line, true);
            for (std::size_t b = 0; b < n; b++) {
                (pass == 0 ? field[a * n + b] : field[b * n + a]) = line[b];
            }
        }
    }
    double sum = 0.0;
    double squares = 0.0;
    for (const std::complex<float> &value : field) {
        sum += value.real();
        squares += static_cast<double>(value.real()) * value.real();
    }
    const double mean = sum / static_cast<double>(field.size());
    const double deviation = std::sqrt(std::max(squares / static_cast<double>(field.size()) - mean * mean, 1e-12));
    std::vector<std::uint8_t> pixels(n * n * 4, 255);
    for (std::size_t i = 0; i < field.size(); i++) {
        const double unit = (field[i].real() - mean) / deviation;
        pixels[i * 4] = static_cast<std::uint8_t>(std::lround(std::clamp(0.5 + unit / 6.0, 0.0, 1.0) * 255.0));
        pixels[i * 4 + 1] = pixels[i * 4];
        pixels[i * 4 + 2] = pixels[i * 4];
    }
    return pixels;
}

// A texel of the gust field, as the grass's sampler reads it: red, repeated across the world.
float GustTexel(const std::vector<std::uint8_t> &pixels, int x, int y) {
    constexpr int n = static_cast<int>(kGustSize);
    const int     wrapped_x = ((x % n) + n) % n;
    const int     wrapped_y = ((y % n) + n) % n;
    return static_cast<float>(pixels[(static_cast<std::size_t>(wrapped_y) * kGustSize + static_cast<std::size_t>(wrapped_x)) * 4]) / 255.0f;
}

// The field filtered between texels at a place in texels, as the GPU's linear sampler filters it.
float GustSample(const std::vector<std::uint8_t> &pixels, float u, float v) {
    const float x = u - 0.5f;
    const float y = v - 0.5f;
    const float left = std::floor(x);
    const float top = std::floor(y);
    const float across = x - left;
    const float down = y - top;
    const int   column = static_cast<int>(left);
    const int   row = static_cast<int>(top);
    const float upper = GustTexel(pixels, column, row) * (1.0f - across) + GustTexel(pixels, column + 1, row) * across;
    const float lower = GustTexel(pixels, column, row + 1) * (1.0f - across) + GustTexel(pixels, column + 1, row + 1) * across;
    return upper * (1.0f - down) + lower * down;
}

// grass.comp's Gust on the CPU, from the same field (kGustCarry, kGustStretch and the copies' offsets as it has them).
constexpr float kGustStretch = 1.6f;
float GustShare(const std::vector<std::uint8_t> &pixels, const Vec3 &at, const Wind &wind, double time, float metre) {
    const float across_length = std::sqrt(wind.toward.x * wind.toward.x + wind.toward.z * wind.toward.z);
    const float speed = across_length > 1e-6f ? std::max(wind.speed, 0.0f) : 0.0f;
    if (!(speed > 0.0f) || pixels.empty() || !std::isfinite(at.x) || !std::isfinite(at.z)) {
        return 1.0f;
    }
    const float way_x = wind.toward.x / across_length;
    const float way_z = wind.toward.z / across_length;
    const float x = at.x / metre;
    const float z = at.z / metre;
    const float along = x * way_x + z * way_z;
    const float across = -x * way_z + z * way_x;
    const float carried = kGustCarry * std::max(speed, 0.05f) / 0.4f * static_cast<float>(std::fmod(time, 86400.0));
    const float one = GustSample(pixels, (along - carried) / kGustStretch, across);
    const float two = GustSample(pixels, (along - 0.75f * carried) / kGustStretch + 97.0f, across + 41.0f);
    const float small = GustSample(pixels, (along - 1.3f * carried) / kGustStretch * 3.0f + 13.0f, across * 3.0f + 177.0f);
    const float deviations = ((one - 0.5f) * 0.75f + (two - 0.5f) * 0.55f + (small - 0.5f) * 0.35f) * 6.0f;
    const float strength = 0.2f + 0.3f * std::clamp(wind.gustiness, 0.0f, 1.0f);
    return std::max(1.0f + strength * deviations, 0.2f);
}

std::vector<std::uint8_t> GrassPicture() {
    constexpr int             size = static_cast<int>(kGrassPictureSize);
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(size) * size * 4, 0);
    // Clear texels hold the blades' middle colour, so filtering at their edges takes no dark fringe.
    for (std::size_t i = 0; i < pixels.size(); i += 4) {
        pixels[i] = 205;
        pixels[i + 1] = 215;
        pixels[i + 2] = 180;
    }
    std::uint32_t state = 0x6A09E667u;
    const auto    next = [&state] {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return static_cast<float>(state & 0xFFFFFF) / 16777216.0f;
    };
    constexpr int kBlades = 56;
    for (int blade = 0; blade < kBlades; blade++) {
        const float foot_x = 10.0f + next() * (size - 20.0f);
        const float height = (0.45f + 0.55f * next()) * (size - 4.0f);
        const float width = 3.0f + 4.0f * next();
        const float bend = (next() - 0.5f) * 0.9f * height * 0.35f;
        const float light = 0.85f + 0.3f * next();
        // Each blade's own opacity, from just over the cut-off to whole: a clump thinning with distance loses its blades one by one (grass.comp).
        const float own = 0.52f + 0.48f * next();
        for (int y = size - 1; y >= 0; y--) {
            const float t = (static_cast<float>(size - 1 - y)) / height;
            if (t > 1.0f) {
                break;
            }
            const float middle = foot_x + bend * t * t;
            const float half = 0.5f * width * std::pow(1.0f - t, 0.7f) + 0.35f;
            const float shade = (0.58f + 0.42f * t) * light;
            for (int x = static_cast<int>(std::floor(middle - half - 1.0f)); x <= static_cast<int>(std::ceil(middle + half + 1.0f)); x++) {
                if (x < 0 || x >= size) {
                    continue;
                }
                const float cover = std::clamp(half - std::abs(static_cast<float>(x) + 0.5f - middle) + 0.5f, 0.0f, 1.0f);
                if (cover <= 0.0f) {
                    continue;
                }
                std::uint8_t *texel = &pixels[(static_cast<std::size_t>(y) * size + static_cast<std::size_t>(x)) * 4];
                const float   r = std::min(shade * (0.92f + 0.12f * t), 1.0f);
                const float   g = std::min(shade, 1.0f);
                const float   b = std::min(shade * (0.9f - 0.2f * t), 1.0f);
                const float   a = std::max(static_cast<float>(texel[3]) / 255.0f, cover * own);
                texel[0] = static_cast<std::uint8_t>(std::lround(255.0f * (r * cover + static_cast<float>(texel[0]) / 255.0f * (1.0f - cover))));
                texel[1] = static_cast<std::uint8_t>(std::lround(255.0f * (g * cover + static_cast<float>(texel[1]) / 255.0f * (1.0f - cover))));
                texel[2] = static_cast<std::uint8_t>(std::lround(255.0f * (b * cover + static_cast<float>(texel[2]) / 255.0f * (1.0f - cover))));
                texel[3] = static_cast<std::uint8_t>(std::lround(255.0f * a));
            }
        }
    }
    return pixels;
}
constexpr ObjectKey     kGrassKey = static_cast<ObjectKey>(0xF7A5500000000001ull);
constexpr ObjectKey     kThinGrassKey = static_cast<ObjectKey>(0xF7A5500000000002ull);

// Where a shelter map was drawn: its middle on the ground's plane, its top and the heights its depth spans down from there, half its width.
struct ShelterPlace {
    float x = 0.0f;
    float z = 0.0f;
    float eye_y = 0.0f; // the camera's height it was drawn for
    float top = 0.0f;
    float span = 1.0f;
    float reach = 1.0f;
    float metre = 1.0f;
    std::uint64_t generation = 0; // which drawing it was (RenderShelter): none older than what's kept, or than a forgetting, is kept
};

// A level of the ground map grass grows from (RenderGroundMap): its picture, where it was drawn, and what it grows: blades from one distance to
// another (metres), so many a texel within kGrassWhole, at most so many (grass.comp).
struct GroundLevel {
    Image         color;
    ShadowMap     depth;
    ShelterPlace  place;
    std::uint64_t serial = 0;
    bool          valid = false;
    std::uint32_t size = 512;
    float         reach = 32.0f; // half its width
    float         above = 40.0f; // its heights over the eye, and under
    float         below = 40.0f;
    float         from = 0.0f;
    float         to = 22.0f;
    float         per_texel = 1.0f;
    std::uint32_t most_here = 1;
    bool          blades = false; // its texels grow thin blades (a clump of them each), else cards
    int           beneath = -1;   // a layer peeled under the level of this index, on its texels: the ground under an arch or a bridge
};
constexpr float kLayerGap = 2.0f; // metres a layer beneath lies under the one above, at least
constexpr std::chrono::milliseconds kNothingToShowOn{5};

constexpr std::uint64_t kFramesPerCheck = 64;
constexpr int           kMostFramesAhead = 2;
// Clean checks before a frame stops queueing ahead, doubled each time that proves too soon.
constexpr int kFirstCleanChecks = 16;

double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// How much a plant's box is grown each way for its sway before it's taken to be off the screen (OutsideView), a share of its size: a crown's top bends
// along the wind by an eighth of its height at the strongest (Sway::bend), a strand by its cells' flutter; a fifth keeps a leaf swaying into view drawn.
constexpr float kPlantViewMargin = 0.2f;

// Two threads share this when paced. The game's thread describes ticks, and knows what exists through known_textures_ and known_meshes_, so it never touches what the render
// thread is using. The render thread plays ticks. Everything Vulkan, and the maps behind it, is under gpu_lock_; handing ticks over is under hand_lock_.
// A driver can spend a whole refresh inside a frame's waits, and a load makes the game's thread ask for gpu_lock_ hundreds of times, so the render thread lets it go for them: see
// WithoutGpuLock. drawing_lock_ stays held from a frame's start to its end, for anything else that would draw.
thread_local bool t_render_thread = false;

const char *OutputName(VkColorSpaceKHR space) {
    return space == VK_COLOR_SPACE_HDR10_ST2084_EXT ? "HDR10" : space == VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT ? "scRGB" : "SDR";
}

// What a draw does to motion and reactive, by its class, and what's written for it.
struct MotionUse {
    MotionRole    role = MotionRole::None;
    float         reactive = 0.0f;
    std::uint32_t flags = 0;
    bool          world = false; // in the world, so it takes TAA's jitter
};

// The most pixels a render scale may draw: 8K's.
constexpr double kMostScaledPixels = 7680.0 * 4320.0;
constexpr float  kLeastRenderScale = 0.25f; // the smallest picture, by the window's size each way

// TAA's jitter: the Halton (2, 3) points, a new one each frame that counts, in pixels about the pixel's middle.
constexpr std::uint32_t kJitterPhases = 8;
constexpr float Halton(std::uint32_t index, std::uint32_t base) {
    float result = 0.0f;
    float fraction = 1.0f;
    for (; index > 0; index /= base) {
        fraction /= static_cast<float>(base);
        result += fraction * static_cast<float>(index % base);
    }
    return result;
}

// Where the phases' middle is, so the jitter is centred on the pixel and the picture doesn't sit a little to one side.
constexpr float HaltonMean(std::uint32_t base) {
    float sum = 0.0f;
    for (std::uint32_t phase = 1; phase <= kJitterPhases; phase++) {
        sum += Halton(phase, base);
    }
    return sum / static_cast<float>(kJitterPhases);
}

// How much TAA's sharpen gives back, of the most it allows: light, as the owner chose. Rebuilding each frame at the pixels' middles softens a little,
// which 0.8 gives back with textures' detail as drawn (measured on Queens' walls); more starts to sharpen them past it.
constexpr float kTaaSharpness = 0.8f;

// How far below its top a path's earth would lie where its map's red is 0 (MeshDraw::path_map), in metres: its bank and ruts, seen by parallax.
// Its bank's foot, at kPathFloor's red, lies 4.4 cm down.
constexpr float kPathDepth = 0.08f;

// How far off a path's plane the ground under it may lie, either way, in metres, for it to be laid onto it: past that, what's there isn't the
// ground under the path (a step, a bridge over it).
constexpr float kPathReach = 0.4f;

// FSR's textures' mip bias, added to TAA's: AMD's log2(render / display) - 1, FSR's render and display being the same size. Drawn smaller than the
// window, TAA's half step of the scale is added, as under TAA.
constexpr float kFsrMipBias = -1.0f;

// How much FSR's RCAS sharpens after it, 0 to 1.
constexpr float kFsrSharpness = 0.5f;

// Scaled up to the window from half its size or less, how much of what the scaling softens is given back (output.frag, Upscaled): against the
// filtered read, held within the texels around, so edges don't ring.
constexpr float kUpscaleSharpen = 0.6f;

class VulkanRenderer final : public Renderer {
public:
    explicit VulkanRenderer(const VulkanHost &host)
        : host_(host), frame_{host.frame_width, host.frame_height}, gpu_(host), pipelines_(gpu_.Device(), gpu_.Physical(), host.pipeline_cache, (host.motion || host.taa_ready || host.anti_aliasing == AntiAliasing::Taa || host.anti_aliasing == AntiAliasing::Fsr) && gpu_.IndependentBlend()), workers_(host.workers >= 0 ? std::min(host.workers, kMostWorkers) : DefaultWorkers(std::thread::hardware_concurrency())) {
        if (host.motion && !gpu_.IndependentBlend()) {
            throw std::runtime_error("motion needs a GPU that blends its attachments each their own way (independentBlend)");
        }
        present_mode_.store(host.present_mode);
        display_output_.store(host.display_output);
        paper_white_.store(host.paper_white);
        peak_brightness_.store(host.peak_brightness);
        frame_limit_.store(host.frame_limit);
        anisotropy_.store(host.anisotropy);
        anti_aliasing_.store(host.anti_aliasing);
        planar_.store(host.planar_reflections);
        shadow_size_wanted_.store(host.shadow_map_size);
        occlusion_wanted_.store(host.ambient_occlusion);
        bloom_wanted_.store(host.bloom);
        clarity_wanted_.store(host.water_clarity);
        lights_wanted_.store(host.point_lights);
        TakeQualitySettings();
        render_scale_ = host.render_scale;
        limit_followed_ = host.frame_limit;
        CreateFrames();
        host_.pixel_size(&window_width_, &window_height_);
        out_width_ = shaped_window_width_ = window_width_;
        out_height_ = shaped_window_height_ = window_height_;
        Scaled(window_width_, window_height_, &target_width_, &target_height_);
        wanted_width_ = target_width_;
        wanted_height_ = target_height_;
        shaped_width_ = target_width_;
        shaped_height_ = target_height_;
        CreateTarget();
        CreateDrawing();
        PrepareOutputs();
        // FSR's pipelines at start too, as TAA's, so turning it on doesn't pause.
        if ((host.taa_ready || host.anti_aliasing == AntiAliasing::Fsr) && pipelines_.Motion()) {
            fsr_ready_.store(fsr_.Prepare());
        }
        if (host_.paced) {
            if (!gpu_.HasWindow()) {
                throw std::runtime_error("pacing needs a window");
            }
            tick_clock_.SetTickLength(1.0 / host_.tick_rate);
            tick_clock_.SetCushion(host_.cushion);
            interpolate_.store(host_.interpolate);
            render_thread_ = std::thread([this] { RenderThread(); });
        }
    }

    ~VulkanRenderer() override {
        if (render_thread_.joinable()) {
            {
                const std::scoped_lock hand(hand_lock_);
                stop_ = true;
            }
            hand_changed_.notify_all();
            render_thread_.join();
        }
        try {
            FinishLinking();
        } catch (const std::exception &) {
            // Going away: nothing is left to tell, and nothing more depends on it.
        }
        try {
            CloseOpenFrame();
        } catch (const std::exception &) {
            // As above.
        }
        vkDeviceWaitIdle(gpu_.Device());
        DestroyDrawing();
        for (Image &image : unused_images_) {
            gpu_.DestroyImage(image);
        }
        for (Buffer &buffer : unused_buffers_) {
            gpu_.DestroyBuffer(buffer);
        }
        for (Frame &frame : frames_) {
            for (Image &image : frame.retired) {
                gpu_.DestroyImage(image);
            }
            for (Buffer &buffer : frame.retired_buffers) {
                gpu_.DestroyBuffer(buffer);
            }
            gpu_.DestroyBuffer(frame.vertices);
            gpu_.DestroyBuffer(frame.objects);
            gpu_.DestroyBuffer(frame.point_lights);
            if (frame.lean_objects.buffer != VK_NULL_HANDLE) {
                gpu_.DestroyBuffer(frame.lean_objects);
                gpu_.DestroyBuffer(frame.lean_point_lights);
            }
            gpu_.DestroyShadowMap(shadow_map_); // once: it's emptied
            gpu_.DestroyShadowMap(shadow_stand_in_);
            gpu_.DestroyShadowMap(shelter_map_);
            for (GroundLevel &level : ground_) {
                gpu_.DestroyShadowMap(level.depth);
                if (level.color.image != VK_NULL_HANDLE) {
                    gpu_.DestroyImage(level.color);
                }
            }
            if (frame.grass_levels.buffer != VK_NULL_HANDLE) {
                gpu_.DestroyBuffer(frame.grass_levels);
            }
            if (frame.grass_count.buffer != VK_NULL_HANDLE) {
                gpu_.DestroyBuffer(frame.grass_count);
            }
            if (frame.trail_pushes.buffer != VK_NULL_HANDLE) {
                gpu_.DestroyBuffer(frame.trail_pushes);
            }
            for (Image &map : trail_) {
                if (map.image != VK_NULL_HANDLE) {
                    gpu_.DestroyImage(map);
                }
            }
            if (grass_draw_.buffer != VK_NULL_HANDLE) {
                gpu_.DestroyBuffer(grass_draw_);
            }
            if (grass_blades_draw_.buffer != VK_NULL_HANDLE) {
                gpu_.DestroyBuffer(grass_blades_draw_);
            }
            gpu_.DestroyEnvironmentMap(environment_);
            gpu_.DestroyBuffer(frame.uploads);
            if (frame.depth_reads.buffer != VK_NULL_HANDLE) {
                gpu_.DestroyBuffer(frame.depth_reads);
            }
            if (frame.shelter_read.buffer != VK_NULL_HANDLE) {
                gpu_.DestroyBuffer(frame.shelter_read);
            }
            if (frame.pixels.buffer != VK_NULL_HANDLE) {
                gpu_.DestroyBuffer(frame.pixels);
            }
            vkDestroyFence(gpu_.Device(), frame.done, nullptr);
            vkDestroySemaphore(gpu_.Device(), frame.acquired, nullptr);
            if (frame.timestamps != VK_NULL_HANDLE) {
                vkDestroyQueryPool(gpu_.Device(), frame.timestamps, nullptr);
            }
        }
    }

    const std::string &DeviceName() const { return gpu_.Name(); }

    GpuFacts Facts() const {
        GpuFacts facts = {.name = gpu_.Name(), .memory = gpu_.Room().size};
        switch (gpu_.Type()) {
            case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
                facts.kind = GpuKind::Discrete;
                break;
            case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
                facts.kind = GpuKind::Integrated;
                break;
            case VK_PHYSICAL_DEVICE_TYPE_CPU:
                facts.kind = GpuKind::Software;
                break;
            default:
                facts.kind = GpuKind::Other;
                break;
        }
        return facts;
    }

    // The output pass's pipelines for every format ChooseSurfaceFormat names and each a picture is read in, so that none is made while drawing, even when the window
    // is made again on another display. A format the GPU can't draw to can't be given either. A window offered none of them gets its first offer, made here as it's taken.
    void PrepareOutputs() {
        if (gpu_.HasWindow() && gpu_.ImageFormat() != VK_FORMAT_UNDEFINED) {
            pipelines_.PrepareOutput(gpu_.ImageFormat());
        }
        for (const VkFormat format : {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_FORMAT_A2R10G10B10_UNORM_PACK32,
                                      VK_FORMAT_R16G16B16A16_SFLOAT}) {
            VkFormatProperties properties;
            vkGetPhysicalDeviceFormatProperties(gpu_.Physical(), format, &properties);
            if ((properties.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) != 0) {
                pipelines_.PrepareOutput(format);
            }
        }
    }

    DisplayOutput ShownOutput() {
        const std::scoped_lock gpu(gpu_lock_);
        if (!gpu_.HasWindow()) {
            return DisplayOutput::Sdr;
        }
        const VkColorSpaceKHR space = gpu_.ImageColorSpace();
        return space == VK_COLOR_SPACE_HDR10_ST2084_EXT ? DisplayOutput::Hdr10 : space == VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT ? DisplayOutput::ScRgb : DisplayOutput::Sdr;
    }

    std::string WindowDescription() {
        const std::scoped_lock gpu(gpu_lock_);
        if (!gpu_.HasWindow()) {
            return "none";
        }
        return std::format("{}x{}, {}, format {}, colour space {}, {} images, {}, target times {}, HDR metadata {}, offered {}", gpu_.Extent().width, gpu_.Extent().height, OutputName(gpu_.ImageColorSpace()),
                           static_cast<int>(gpu_.ImageFormat()), static_cast<int>(gpu_.ImageColorSpace()), gpu_.Images().size(), gpu_.HoldsFrames() ? "FIFO" : "not FIFO",
                           gpu_.TimesPresents() ? "on" : "off", gpu_.SendsHdrMetadata() ? "can be sent" : "can't be sent", gpu_.OfferedFormats());
    }

    TextureId CreateTexture(const TextureDesc &desc) override {
        const std::scoped_lock gpu(gpu_lock_);
        const bool             compressed = desc.format != TextureFormat::Rgba8 && gpu_.CompressedTextures();
        const VkFormat         format = !compressed ? kColorFormat : desc.format == TextureFormat::Bc4 ? VK_FORMAT_BC4_UNORM_BLOCK : VK_FORMAT_BC5_UNORM_BLOCK;
        // A colour texture that comes with one level is given a whole chain, made from it (MakeMips): sampled from afar without one, its texels
        // shimmer and a cutout's leaves come and go as the view moves. DC_NOKTUS_MIPS=0 leaves textures as they come, for comparing.
        const bool    auto_mips = MipsOn() && !compressed && desc.format == TextureFormat::Rgba8 && desc.levels <= 1 && std::max(desc.width, desc.height) >= 8;
        const auto    levels = auto_mips ? static_cast<std::uint32_t>(std::bit_width(std::max(desc.width, desc.height))) : desc.levels;
        Image image = gpu_.MakeImage(desc.width, desc.height, levels,
                                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | (compressed ? 0u : VK_IMAGE_USAGE_TRANSFER_SRC_BIT) |
                                         (auto_mips ? VK_IMAGE_USAGE_STORAGE_BIT : 0u),
                                     format);
        if (auto_mips) {
            for (std::uint32_t level = 0; level < levels; level++) {
                VkImageViewCreateInfo view = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
                view.image = image.image;
                view.viewType = VK_IMAGE_VIEW_TYPE_2D;
                view.format = format;
                view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, level, 1, 0, 1};
                VkImageView made = VK_NULL_HANDLE;
                Check(vkCreateImageView(gpu_.Device(), &view, nullptr, &made), "vkCreateImageView");
                image.level_views.push_back(made);
            }
        }
        image.has_alpha = desc.has_alpha;
        image.compressed = compressed;
        image.auto_mips = auto_mips;
        // Addressed at its logical size: its placement carries texels to its pixels, as a surface's does.
        image.logical_width = desc.logical_width == 0 ? desc.width : desc.logical_width;
        image.logical_height = desc.logical_height == 0 ? desc.height : desc.logical_height;
        image.scale_x = static_cast<float>(desc.width) / static_cast<float>(image.logical_width);
        image.scale_y = static_cast<float>(desc.height) / static_cast<float>(image.logical_height);
        const auto id = static_cast<TextureId>(++next_texture_);
        // A load makes hundreds, and the queue may be busy showing a frame for a whole refresh. Paced, only a tick after this one can use it, and that's played by a frame that clears it first.
        if (host_.paced) {
            uncleared_textures_.push_back(id);
        } else {
            gpu_.OneShot([&](VkCommandBuffer commands) { ClearNewTexture(commands, image); });
        }
        textures_[id] = image;
        known_textures_[id] = {.width = image.width, .height = image.height, .logical_width = image.logical_width, .logical_height = image.logical_height, .levels = desc.levels,
                               .has_alpha = desc.has_alpha, .format = desc.format, .unpacked = desc.format != TextureFormat::Rgba8 && !compressed};
        return id;
    }

    void UpdateTexture(TextureId texture, std::uint32_t level, const TexelRect &rect, std::span<const std::uint8_t> pixels) override {
        const TextureFacts *image = LiveTexture(texture);
        if (image == nullptr || image->surface || level >= image->levels || rect.width == 0 || rect.height == 0) {
            return;
        }
        // Compared by subtraction, because a far-off rectangle's end would wrap round to a small number.
        const std::uint32_t width = std::max(image->width >> level, 1u);
        const std::uint32_t height = std::max(image->height >> level, 1u);
        if (rect.x >= width || rect.width > width - rect.x || rect.y >= height || rect.height > height - rect.y) {
            return;
        }
        // Compressed: whole blocks, from a block's corner, but where the level's edge ends one.
        std::vector<std::uint8_t> unpacked;
        std::size_t               bytes = static_cast<std::size_t>(rect.width) * rect.height * 4;
        if (image->format != TextureFormat::Rgba8) {
            const bool whole = rect.x % 4 == 0 && rect.y % 4 == 0 && (rect.width % 4 == 0 || rect.x + rect.width == width) &&
                               (rect.height % 4 == 0 || rect.y + rect.height == height);
            const std::size_t blocks = static_cast<std::size_t>((rect.width + 3) / 4) * ((rect.height + 3) / 4);
            const std::size_t block_bytes = image->format == TextureFormat::Bc4 ? 8 : 16;
            if (!whole || pixels.size() < blocks * block_bytes) {
                return;
            }
            if (image->unpacked) {
                unpacked = UnpackBlocks(image->format, rect.width, rect.height, pixels.first(blocks * block_bytes));
                pixels = unpacked;
            } else {
                bytes = blocks * block_bytes;
            }
        }
        if (pixels.size() < bytes) {
            return;
        }
        if (image->format == TextureFormat::Rgba8) {
            NoteAlpha(known_textures_.at(texture), level, rect, pixels.first(bytes));
        }
        if (Describing()) {
            // A copy's buffer offset must be a whole texel block (16 bytes for BC5) as well as a texel (4): every update starts on 16.
            tick_->pixels.resize((tick_->pixels.size() + 15) & ~std::size_t(15));
            const std::size_t first_byte = tick_->pixels.size();
            tick_->pixels.insert(tick_->pixels.end(), pixels.begin(), pixels.begin() + static_cast<std::ptrdiff_t>(bytes));
            tick_->Record(Tick::UpdateTexture{texture, level, rect, first_byte}, PassNow());
            return;
        }
        const std::scoped_lock gpu(gpu_lock_);
        Buffer                 staging = gpu_.MakeBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        std::memcpy(staging.mapped, pixels.data(), bytes);
        const Image &target = textures_.at(texture);
        Recording([&](VkCommandBuffer commands) {
            UploadTexture(commands, target, level, rect, staging.buffer, 0);
            // Outside a tick, its chain made at once (MakeMips): no draw of a tick's would find it stale.
            if (target.auto_mips && level == 0) {
                MakeMips(commands, target);
            }
        });
        mips_stale_.erase(target.image);
        gpu_.DestroyBuffer(staging);
    }

    void DestroyTexture(TextureId texture) override {
        if (LiveTexture(texture) == nullptr || texture == last_frame_ || texture == white_) {
            return;
        }
        screen_pictures_.erase(texture);
        if (texture == recording_to_ && in_tick_) {
            DrawTo(SurfaceId::None);
        }
        known_textures_.erase(texture);
        doomed_textures_[texture] = TicksStillUsing();
    }

    MeshId CreateMesh(std::span<const Vertex3D> vertices, std::span<const std::uint32_t> indices) override {
        const std::scoped_lock gpu(gpu_lock_);
        Mesh mesh;
        mesh.vertices = gpu_.MakeBuffer(std::max<VkDeviceSize>(vertices.size() * sizeof(GpuVertex3D), 16),
                                        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | (pipelines_.Motion() ? VK_BUFFER_USAGE_TRANSFER_SRC_BIT : 0u), Gpu::Placement::Device);
        mesh.vertex_count = vertices.size();
        mesh.indices = gpu_.MakeBuffer(std::max<VkDeviceSize>(indices.size_bytes(), 16), VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, Gpu::Placement::Device);
        FillVertices(mesh.vertices.buffer, vertices);
        Fill(mesh.indices.buffer, indices.data(), indices.size_bytes());
        const auto id = static_cast<MeshId>(++next_mesh_);
        meshes_[id] = mesh;
        known_meshes_[id] = {vertices.size(), LeastAlpha(vertices), BoundsOf(vertices)};
        return id;
    }

    void UpdateMesh(MeshId id, std::uint32_t first, std::span<const Vertex3D> vertices) override {
        const MeshFacts *facts = LiveMesh(id);
        if (facts == nullptr || vertices.empty() || first + vertices.size() > facts->vertices) {
            return;
        }
        known_meshes_.at(id).min_alpha = std::min(facts->min_alpha, LeastAlpha(vertices));
        known_meshes_.at(id).bounds.Merge(BoundsOf(vertices));
        if (Describing()) {
            const auto first_vertex = static_cast<std::uint32_t>(tick_->vertices.size());
            tick_->vertices.insert(tick_->vertices.end(), vertices.begin(), vertices.end());
            tick_->mesh_updates.push_back({id, first, first_vertex, static_cast<std::uint32_t>(vertices.size())});
            tick_->Record(Tick::UpdateMesh{static_cast<std::uint32_t>(tick_->mesh_updates.size() - 1)}, PassNow());
            return;
        }
        const std::scoped_lock gpu(gpu_lock_);
        const VkDeviceSize     bytes = vertices.size() * sizeof(GpuVertex3D);
        const VkBufferCopy     copy = {0, first * sizeof(GpuVertex3D), bytes};
        Buffer                 staging = gpu_.MakeBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        WriteVertices(static_cast<GpuVertex3D *>(staging.mapped), vertices);
        Mesh          &mesh = meshes_.at(id);
        mesh.fresh = 2; // moved, so the frames after keep where
        const VkBuffer target = mesh.vertices.buffer;
        Recording([&](VkCommandBuffer commands) { vkCmdCopyBuffer(commands, staging.buffer, target, 1, &copy); });
        gpu_.DestroyBuffer(staging);
    }

    void DestroyMesh(MeshId id) override {
        if (LiveMesh(id) == nullptr) {
            return;
        }
        known_meshes_.erase(id);
        doomed_meshes_[id] = TicksStillUsing();
    }

    MeshId CreateSkinnedMesh(std::span<const Vertex3D> vertices, std::span<const std::uint32_t> indices, std::span<const SkinWeights> weights,
                             std::span<const Mat4> inverse_binds, std::span<const std::int32_t> parents) override {
        if (weights.size() != vertices.size() || inverse_binds.empty() || inverse_binds.size() > 0x10000 || (!parents.empty() && parents.size() != inverse_binds.size())) {
            return MeshId::None;
        }
        for (std::size_t j = 0; j < parents.size(); j++) {
            if (parents[j] >= static_cast<std::int32_t>(j) || parents[j] < -1) {
                return MeshId::None;
            }
        }
        std::vector<GpuInfluence> influences(weights.size());
        for (std::size_t i = 0; i < weights.size(); i++) {
            for (std::size_t k = 0; k < 8; k++) {
                if (weights[i].weights[k] != 0.0f && weights[i].joints[k] >= inverse_binds.size()) {
                    return MeshId::None;
                }
                influences[i].joints[k / 2] |= static_cast<std::uint32_t>(weights[i].joints[k]) << (16 * (k % 2));
                (k < 4 ? influences[i].first : influences[i].second)[k % 4] = weights[i].weights[k];
            }
        }
        const std::scoped_lock gpu(gpu_lock_);
        Mesh               mesh;
        const VkDeviceSize bytes = std::max<VkDeviceSize>(vertices.size() * sizeof(GpuVertex3D), 16);
        constexpr VkBufferUsageFlags filled = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        mesh.vertices = gpu_.MakeBuffer(bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                                   (pipelines_.Motion() ? VK_BUFFER_USAGE_TRANSFER_SRC_BIT : 0u), Gpu::Placement::Device);
        mesh.rest = gpu_.MakeBuffer(bytes, filled, Gpu::Placement::Device);
        mesh.influences = gpu_.MakeBuffer(std::max<VkDeviceSize>(influences.size() * sizeof(GpuInfluence), 16), filled, Gpu::Placement::Device);
        mesh.vertex_count = vertices.size();
        mesh.indices = gpu_.MakeBuffer(std::max<VkDeviceSize>(indices.size_bytes(), 16), VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, Gpu::Placement::Device);
        FillVertices(mesh.vertices.buffer, vertices);
        FillVertices(mesh.rest.buffer, vertices);
        Fill(mesh.influences.buffer, influences.data(), influences.size() * sizeof(GpuInfluence));
        Fill(mesh.indices.buffer, indices.data(), indices.size_bytes());
        mesh.inverse_binds.assign(inverse_binds.begin(), inverse_binds.end());
        mesh.parents.assign(parents.begin(), parents.end());
        mesh.parents.resize(inverse_binds.size(), -1);
        const auto id = static_cast<MeshId>(++next_mesh_);
        meshes_[id] = std::move(mesh);
        const Bounds rest = BoundsOf(vertices);
        known_meshes_[id] = {vertices.size(), LeastAlpha(vertices), rest, {inverse_binds.begin(), inverse_binds.end()}, rest};
        return id;
    }

    void PoseMesh(MeshId id, std::span<const Mat4> joints, std::span<const MorphWeight> morphs) override {
        const auto facts = known_meshes_.find(id);
        if (facts == known_meshes_.end() || facts->second.inverse_binds.empty() || joints.size() != facts->second.inverse_binds.size() ||
            morphs.size() > kMostMorphWeights) {
            return;
        }
        float reach = 0.0f; // how far the targets can carry the rest, at most
        for (std::size_t m = 0; m < morphs.size(); m++) {
            if (morphs[m].target >= facts->second.targets || !std::isfinite(morphs[m].weight) || (m > 0 && morphs[m].target == morphs[0].target)) {
                return;
            }
            reach += std::fabs(morphs[m].weight);
        }
        // Each posed point is its rest place, moved by its targets, carried by its joints, weighed, and what's left at rest: within the boxes the
        // joints carry the rest's box to (grown by as far as the targets reach), and that box's own.
        Bounds rest = facts->second.rest;
        if (reach > 0.0f && !rest.Empty()) {
            // Either way along each axis as far as the offsets go either way: a weight below 0 turns an offset about.
            const Vec3 &low = facts->second.morph_low;
            const Vec3 &high = facts->second.morph_high;
            const Vec3  most = {std::max(-low.x, high.x), std::max(-low.y, high.y), std::max(-low.z, high.z)};
            rest.low = {rest.low.x - reach * most.x, rest.low.y - reach * most.y, rest.low.z - reach * most.z};
            rest.high = {rest.high.x + reach * most.x, rest.high.y + reach * most.y, rest.high.z + reach * most.z};
        }
        Bounds posed = rest;
        if (!rest.Empty()) {
            for (std::size_t j = 0; j < joints.size(); j++) {
                const Mat4 skin = Multiply(joints[j], facts->second.inverse_binds[j]);
                for (int corner = 0; corner < 8; corner++) {
                    const Vec3 at = {(corner & 1) != 0 ? rest.high.x : rest.low.x, (corner & 2) != 0 ? rest.high.y : rest.low.y,
                                     (corner & 4) != 0 ? rest.high.z : rest.low.z};
                    posed.Add({skin[0] * at.x + skin[4] * at.y + skin[8] * at.z + skin[12], skin[1] * at.x + skin[5] * at.y + skin[9] * at.z + skin[13],
                               skin[2] * at.x + skin[6] * at.y + skin[10] * at.z + skin[14]});
                }
            }
        }
        facts->second.bounds.Merge(posed);
        if (Describing()) {
            const auto first_joint = static_cast<std::uint32_t>(tick_->joints.size());
            tick_->joints.insert(tick_->joints.end(), joints.begin(), joints.end());
            const auto first_morph = static_cast<std::uint32_t>(tick_->morphs.size());
            tick_->morphs.insert(tick_->morphs.end(), morphs.begin(), morphs.end());
            tick_->mesh_updates.push_back({.mesh = id, .first_joint = first_joint, .joint_count = static_cast<std::uint32_t>(joints.size()),
                                           .first_morph = first_morph, .morph_count = static_cast<std::uint32_t>(morphs.size())});
            tick_->Record(Tick::UpdateMesh{static_cast<std::uint32_t>(tick_->mesh_updates.size() - 1)}, PassNow());
            return;
        }
        // Between ticks, posed at once.
        const std::scoped_lock gpu(gpu_lock_);
        Mesh                  &mesh = meshes_.at(id);
        const VkDeviceSize     bytes = joints.size() * sizeof(GpuJoint);
        Buffer                 staging = gpu_.MakeBuffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        WritePalette(static_cast<GpuJoint *>(staging.mapped), mesh, joints);
        mesh.fresh = 2;
        Recording([&](VkCommandBuffer commands) { RecordSkin(commands, mesh, mesh.vertices.buffer, staging.buffer, 0, bytes, morphs); });
        gpu_.DestroyBuffer(staging);
    }

    void MorphMesh(MeshId id, std::span<const Vec3> offsets, std::uint32_t targets) override {
        const auto facts = known_meshes_.find(id);
        if (facts == known_meshes_.end() || facts->second.inverse_binds.empty() || facts->second.targets != 0 || targets == 0 ||
            offsets.size() != static_cast<std::size_t>(targets) * facts->second.vertices) {
            return;
        }
        Vec3 low{};
        Vec3 high{};
        for (const Vec3 &offset : offsets) {
            low = {std::min(low.x, offset.x), std::min(low.y, offset.y), std::min(low.z, offset.z)};
            high = {std::max(high.x, offset.x), std::max(high.y, offset.y), std::max(high.z, offset.z)};
        }
        const std::scoped_lock gpu(gpu_lock_);
        Mesh                  &mesh = meshes_.at(id);
        mesh.targets = gpu_.MakeBuffer(std::max<VkDeviceSize>(offsets.size() * 4 * sizeof(float), 16), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                       Gpu::Placement::Device);
        std::vector<float> out(offsets.size() * 4, 0.0f);
        for (std::size_t i = 0; i < offsets.size(); i++) {
            out[i * 4] = offsets[i].x;
            out[i * 4 + 1] = offsets[i].y;
            out[i * 4 + 2] = offsets[i].z;
        }
        Fill(mesh.targets.buffer, out.data(), out.size() * sizeof(float));
        mesh.target_count = targets;
        facts->second.targets = targets;
        facts->second.morph_low = low;
        facts->second.morph_high = high;
    }

    SurfaceId Surface(const SurfaceDesc &desc) override {
        const std::scoped_lock gpu(gpu_lock_);
        const Image image = MakeSurfaceImage(SurfacePlacement(frame_, desc, target_width_, target_height_, fit_), desc.has_alpha, !desc.shares_scene_depth, true);
        const auto  id = static_cast<TextureId>(++next_texture_);
        // As a new texture is: a menu opening makes several, and waiting for the queue each time held the game's thread up for a refresh or more.
        if (host_.paced) {
            uncleared_textures_.push_back(id);
        } else {
            gpu_.OneShot([&](VkCommandBuffer commands) { ClearNewSurface(commands, image); });
        }
        textures_[id] = image;
        surface_descs_[id] = desc;
        known_textures_[id] = {.width = image.width, .height = image.height, .levels = 1, .surface = true, .own_depth = image.depth != VK_NULL_HANDLE || image.depth_deferred,
                               .depth_deferred = image.depth_deferred, .has_alpha = desc.has_alpha};
        return static_cast<SurfaceId>(id);
    }

    void DrawTo(SurfaceId surface) override {
        const auto id = static_cast<TextureId>(surface);
        if (!in_tick_ || id == recording_to_) {
            return;
        }
        if (const TextureFacts *image = LiveTexture(id); id != TextureId::None && (image == nullptr || !image->surface || id == last_frame_)) {
            throw std::invalid_argument("DrawTo: no such surface");
        }
        recording_to_ = id;
        const auto scene = target_scenes_.find(id);
        scene_ = scene != target_scenes_.end() ? scene->second : -1;
        tick_->Record(Tick::DrawTo{id}, PassNow());
    }

    void GrabScreen(SurfaceId surface) override {
        const auto id = static_cast<TextureId>(surface);
        if (in_tick_ && LiveTexture(id) != nullptr && id != last_frame_) {
            tick_->Record(Tick::GrabScreen{id}, PassNow());
            screen_pictures_.insert(id);
        }
    }

    bool CopySceneDepth(const Rect &source) override {
        const TextureFacts *target = LiveTexture(recording_to_);
        if (target == nullptr || !target->own_depth || !in_tick_ || !gpu_.CanBlitDepth()) {
            return false;
        }
        NeedOwnDepth(recording_to_);
        tick_->Record(Tick::CopySceneDepth{source}, PassNow());
        return true;
    }

    TextureId SurfaceTexture(SurfaceId surface) override { return static_cast<TextureId>(surface); }

    TextureId LastFrame() override { return last_frame_; }

    void Blit(TextureId from, const TexelRect &from_rect, TextureId to, const TexelRect &to_rect, Filter filter) override {
        const bool from_screen = from == TextureId::None;
        const bool to_screen = to == TextureId::None;
        if ((!from_screen && LiveTexture(from) == nullptr) || (!to_screen && LiveTexture(to) == nullptr) || to == last_frame_) {
            return;
        }
        if (!in_tick_ && (from_screen || to_screen)) {
            return; // the screen only holds a picture during a tick
        }
        if (!to_screen) {
            TextureFacts &copied = known_textures_.at(to); // copied into, so its pixels are no longer seen
            copied.alpha = {};
            copied.seen = {};
            copied.whole_levels = 0;
        }
        if (Describing()) {
            tick_->Record(Tick::Blit{from, from_rect, to, to_rect, filter}, PassNow());
            if (!to_screen && (from_screen || screen_pictures_.contains(from))) {
                screen_pictures_.insert(to);
            } else if (!to_screen) {
                // Wholly replaced by a plain picture, it's no longer one of the screen. A surface's rectangles are in the size it was asked for.
                const TextureFacts &facts = known_textures_.at(to);
                const auto          desc = surface_descs_.find(to);
                const std::uint32_t width = desc != surface_descs_.end() ? desc->second.width : facts.logical_width;
                const std::uint32_t height = desc != surface_descs_.end() ? desc->second.height : facts.logical_height;
                if (width != 0 && height != 0 && to_rect.x == 0 && to_rect.y == 0 && to_rect.width >= width && to_rect.height >= height) {
                    screen_pictures_.erase(to);
                }
            }
            return;
        }
        const std::scoped_lock gpu(gpu_lock_);
        Copy(textures_.at(from), from_rect, textures_.at(to), to_rect, ToFilter(filter));
    }

    void ReadDepth(std::uint32_t slot, const Rect &area) override {
        if (in_tick_ && slot < kDepthReads) {
            tick_->Record(Tick::ReadDepth{slot, area}, PassNow());
        }
    }

    std::optional<float> DepthResult(std::uint32_t slot) const override {
        if (slot >= kDepthReads) {
            return std::nullopt;
        }
        const std::scoped_lock answers(depth_lock_);
        return depth_results_[slot];
    }

    std::uint64_t DroppedDraws() const override { return dropped_.load(); }

    // Two ways the map takes the wind away. Over the place: the share of the texels within kShelterSpread whose highest surface stands over it, the
    // nearer counting more, so a roof's edge or a canopy shelters by half. Upwind: what stands higher than the place casts a lee behind it, as a
    // wall or a cliff does, out to kShelterLee times its height over the place, weaker with distance (kShelterUpwind at most).
    float Gust(const Vec3 &at, const Wind &wind) const override {
        const float metre = host_.world_units_per_metre > 0.0f && std::isfinite(host_.world_units_per_metre) ? host_.world_units_per_metre : 1.0f;
        // The latest tick's time, in a tick or between ticks.
        return GustShare(GustPixels(), at, wind, static_cast<double>(wind_ticks_) / (host_.tick_rate > 0.0 ? host_.tick_rate : 60.0), metre);
    }

    // The gust field, made the first time it's wanted: the game's thread.
    const std::vector<std::uint8_t> &GustPixels() const {
        if (gust_pixels_.empty()) {
            gust_pixels_ = GustField();
        }
        return gust_pixels_;
    }

    float Shelter(const Vec3 &at, const Vec3 &toward) const override {
        const std::scoped_lock known(shelter_lock_);
        const ShelterPlace    &place = shelter_known_;
        if (shelter_heights_.empty() || !std::isfinite(at.x) || !std::isfinite(at.y) || !std::isfinite(at.z)) {
            return 1.0f;
        }
        const float spread = kShelterSpread * place.metre;
        if (std::abs(at.x - place.x) > place.reach - spread || std::abs(at.z - place.z) > place.reach - spread) {
            return 1.0f;
        }
        const float texel = 2.0f * place.reach / static_cast<float>(kShelterSize);
        const float clearance = kShelterClearance * place.metre;
        const float highest = kShelterHighest * place.metre;
        // How far over the place the highest surface stands at a point, or nothing beyond the map.
        const auto over = [&](float x, float z) -> std::optional<float> {
            const int i = static_cast<int>(std::floor((x - place.x + place.reach) / texel));
            const int j = static_cast<int>(std::floor((z - place.z + place.reach) / texel));
            if (i < 0 || j < 0 || i >= static_cast<int>(kShelterSize) || j >= static_cast<int>(kShelterSize)) {
                return std::nullopt;
            }
            return shelter_heights_[static_cast<std::size_t>(j) * kShelterSize + static_cast<std::size_t>(i)] - at.y;
        };
        const int around = static_cast<int>(std::ceil(spread / texel));
        float     covered = 0.0f;
        float     counted = 0.0f;
        for (int dj = -around; dj <= around; dj++) {
            for (int di = -around; di <= around; di++) {
                const float apart = std::sqrt(static_cast<float>(di * di + dj * dj)) * texel;
                const std::optional<float> above = over(at.x + static_cast<float>(di) * texel, at.z + static_cast<float>(dj) * texel);
                if (apart > spread || !above) {
                    continue;
                }
                const float weight = 1.0f - 0.5f * apart / spread;
                counted += weight;
                covered += *above > clearance && *above < highest ? weight : 0.0f;
            }
        }
        const float overhead = counted > 0.0f ? covered / counted : 0.0f;
        // Up the wind, along the ground's plane, a texel at a time, beside the line too so a thin post doesn't slip between.
        float      lee = 0.0f;
        const float across = std::sqrt(toward.x * toward.x + toward.z * toward.z);
        if (across > 1e-6f && std::isfinite(across)) {
            const float back_x = -toward.x / across;
            const float back_z = -toward.z / across;
            const float farthest = kShelterLee * kShelterLeeHeight * place.metre;
            for (float distance = texel; distance <= farthest; distance += texel) {
                for (const float side : {-texel, 0.0f, texel}) {
                    const std::optional<float> above = over(at.x + back_x * distance - back_z * side, at.z + back_z * distance + back_x * side);
                    if (!above || *above <= clearance || *above >= highest) {
                        continue;
                    }
                    const float reach = kShelterLee * std::min(*above, kShelterLeeHeight * place.metre);
                    lee = std::max(lee, kShelterUpwind * std::clamp(1.0f - distance / reach, 0.0f, 1.0f));
                }
            }
        }
        return (1.0f - overhead) * (1.0f - lee);
    }

    void SetCamera(const Camera &camera) override { camera_ = camera; }

    void SetSceneLight(const SceneLight &light) override {
        const float length = std::sqrt(light.up.x * light.up.x + light.up.y * light.up.y + light.up.z * light.up.z);
        const bool  usable = std::isfinite(length) && std::isfinite(light.ground);
        scene_light_ = {};
        if (usable && length > 1e-6f) {
            scene_light_.up = {light.up.x / length, light.up.y / length, light.up.z / length};
            scene_light_.ground = std::clamp(light.ground, 0.0f, 1.0f);
        }
    }
    void AddPointLight(const PointLight &light) override {
        if (!in_tick_ || tick_->point_lights.size() >= kMostGivenPointLights) {
            return;
        }
        const auto finite = [](std::initializer_list<float> values) { return std::ranges::all_of(values, [](float value) { return std::isfinite(value); }); };
        if (!finite({light.position.x, light.position.y, light.position.z, light.color.r, light.color.g, light.color.b, light.range, light.size}) || !(light.range > 0.0f)) {
            return;
        }
        PointLight kept = light;
        kept.color = {std::max(light.color.r, 0.0f), std::max(light.color.g, 0.0f), std::max(light.color.b, 0.0f), 1.0f};
        kept.size = std::clamp(light.size, 1e-3f, light.range);
        tick_->point_lights.push_back({kept, tick_->ViewIndex(camera_.view), camera_.projection});
    }

    void AddContactShadow(const ContactShadow &shadow) override {
        if (!in_tick_ || tick_->contacts.size() >= kMostGivenContacts) {
            return;
        }
        const auto finite = [](std::initializer_list<float> values) { return std::ranges::all_of(values, [](float value) { return std::isfinite(value); }); };
        const float up = std::sqrt(shadow.up.x * shadow.up.x + shadow.up.y * shadow.up.y + shadow.up.z * shadow.up.z);
        if (!finite({shadow.position.x, shadow.position.y, shadow.position.z, shadow.radius, shadow.strength, up}) || !(shadow.radius > 0.0f) || !(up > 1e-6f) ||
            !(shadow.strength > 0.0f)) {
            return;
        }
        ContactShadow kept = shadow;
        kept.up = {shadow.up.x / up, shadow.up.y / up, shadow.up.z / up};
        kept.strength = std::min(shadow.strength, 1.0f);
        tick_->contacts.push_back({kept, tick_->ViewIndex(camera_.view), camera_.projection});
    }

    void AddGlow(const Glow &glow) override {
        if (!in_tick_ || recording_to_ != TextureId::None || tick_->glows.size() >= kMostGlows) {
            return; // only ever over the screen
        }
        const auto finite = [](std::initializer_list<float> values) { return std::ranges::all_of(values, [](float value) { return std::isfinite(value); }); };
        if (!finite({glow.position.x, glow.position.y, glow.position.z, glow.color.r, glow.color.g, glow.color.b, glow.size, glow.seen_through}) || !(glow.size > 0.0f)) {
            return;
        }
        Glow kept = glow;
        kept.color = {std::max(glow.color.r, 0.0f), std::max(glow.color.g, 0.0f), std::max(glow.color.b, 0.0f), 1.0f};
        tick_->glows.push_back({kept, tick_->ViewIndex(camera_.view), camera_.projection});
        // Glows given one after another are drawn together: the last command grows, which nothing that reads a recorded command minds, as a
        // DrawGlows is a fence in the frame's order and its uses are declared by its kind alone.
        const auto index = static_cast<std::uint32_t>(tick_->glows.size() - 1);
        if (!tick_->commands.empty() && tick_->passes.back() == PassNow()) {
            if (auto *const last = std::get_if<Tick::DrawGlows>(&tick_->commands.back()); last != nullptr && last->first + last->count == index) {
                last->count++;
                return;
            }
        }
        tick_->Record(Tick::DrawGlows{index, 1}, PassNow());
    }

    void AddFire(const Fire &fire) override {
        if (!in_tick_ || recording_to_ != TextureId::None || tick_->fires.size() >= kMostFires) {
            return; // only ever over the screen
        }
        const auto finite = [](std::initializer_list<float> values) { return std::ranges::all_of(values, [](float value) { return std::isfinite(value); }); };
        if (!finite({fire.position.x, fire.position.y, fire.position.z, fire.height, fire.width, fire.light.r, fire.light.g, fire.light.b, fire.fog,
                     fire.seen_through}) ||
            !(fire.height > 0.0f) || !(fire.width > 0.0f)) {
            return;
        }
        Fire kept = fire;
        kept.light = {std::max(fire.light.r, 0.0f), std::max(fire.light.g, 0.0f), std::max(fire.light.b, 0.0f), 1.0f};
        kept.fog = std::clamp(fire.fog, 0.0f, 1.0f);
        kept.seen_through = std::max(fire.seen_through, 0.0f);
        tick_->fires.push_back({kept, tick_->ViewIndex(camera_.view), camera_.projection});
        // Fires given one after another are drawn together, as glows are (AddGlow).
        const auto index = static_cast<std::uint32_t>(tick_->fires.size() - 1);
        if (!tick_->commands.empty() && tick_->passes.back() == PassNow()) {
            if (auto *const last = std::get_if<Tick::DrawFires>(&tick_->commands.back()); last != nullptr && last->first + last->count == index) {
                last->count++;
                return;
            }
        }
        tick_->Record(Tick::DrawFires{index, 1}, PassNow());
    }

    void ApplyHeat(std::span<const HeatSource> sources) override {
        if (!in_tick_ || recording_to_ != TextureId::None) {
            return; // only ever over the screen
        }
        const std::size_t first = tick_->heats.size();
        for (const HeatSource &source : sources) {
            const bool finite = std::isfinite(source.position.x) && std::isfinite(source.position.y) && std::isfinite(source.position.z) &&
                                std::isfinite(source.radius) && std::isfinite(source.height) && std::isfinite(source.strength);
            if (tick_->heats.size() < kMostHeats && finite && source.radius > 0.0f && source.height > 0.0f && source.strength > 0.0f) {
                tick_->heats.push_back(source);
            }
        }
        if (tick_->heats.size() > first) {
            tick_->Record(Tick::ApplyHeat{static_cast<std::uint32_t>(first), static_cast<std::uint32_t>(tick_->heats.size() - first), tick_->ViewIndex(camera_.view),
                                          camera_.projection},
                          PassNow());
        }
    }

    void EndLinearLight() override {
        if (in_tick_) {
            tick_->Record(Tick::EndLinear{}, PassNow());
        }
    }

    void SetWind(const Wind &wind) override {
        if (in_tick_ && std::isfinite(wind.speed) && std::isfinite(wind.toward.x) && std::isfinite(wind.toward.y) && std::isfinite(wind.toward.z)) {
            tick_->wind = wind;
            wind_held_ = wind.held;
        }
    }

    void AddPush(const Push &push) override {
        const bool finite = std::isfinite(push.from.x) && std::isfinite(push.from.y) && std::isfinite(push.from.z) && std::isfinite(push.to.x) &&
                            std::isfinite(push.to.y) && std::isfinite(push.to.z) && std::isfinite(push.radius) && std::isfinite(push.strength);
        if (in_tick_ && finite && push.radius > 0.0f && tick_->pushes.size() < kMostPushes) {
            tick_->pushes.push_back(push);
        }
    }

    void SetPlayer(const Vec3 &place) override {
        if (in_tick_ && std::isfinite(place.x) && std::isfinite(place.y) && std::isfinite(place.z)) {
            tick_->player = place;
        }
    }

    void SetGrassCeiling(float height) override {
        if (in_tick_ && std::isfinite(height)) {
            tick_->grass_ceiling = height;
        }
    }

    void SetSun(const Sun &sun) override {
        if (!in_tick_) {
            return;
        }
        tick_->sun = Tick::SunRecord{sun, tick_->ViewIndex(camera_.view), camera_.projection};
    }

    void SetPass(Pass pass) override { pass_ = pass; }

    void BeginStep(Step step) override {
        if (!in_tick_) {
            return;
        }
        EndStep();
        tick_->steps.push_back({.step = step, .first = static_cast<std::uint32_t>(tick_->commands.size()), .end = 0, .target = recording_to_});
        step_open_ = true;
    }

    void EndStep() override {
        if (!in_tick_ || !step_open_) {
            return;
        }
        step_open_ = false;
        Tick::StepRecord &step = tick_->steps.back();
        step.end = static_cast<std::uint32_t>(tick_->commands.size());
        DeclareUses(*tick_, step, [&](TextureId texture) {
            const TextureFacts *facts = LiveTexture(texture);
            return facts != nullptr && facts->surface && !facts->own_depth;
        });
    }

    void Clear(const Color &color, bool clear_color, float depth, bool clear_depth, const std::optional<Rect> &area) override {
        if (in_tick_ && clear_depth) {
            NeedOwnDepth(recording_to_);
        }
        if (in_tick_) {
            tick_->Record(Tick::Clear{color, clear_color, depth, clear_depth, area, clear_depth && InInterfacePass()}, PassNow());
        }
    }

    void ApplyFocus(const Focus &focus) override {
        const std::array values = {focus.near,     focus.near_band, focus.near_blur, focus.near_spread, focus.far,        focus.far_band,
                                   focus.far_blur, focus.far_spread, focus.haze,      focus.haze_start,  focus.haze_end};
        if (!std::ranges::all_of(values, [](float value) { return std::isfinite(value); })) {
            return; // a distance that isn't one would write NaN over the screen, which anti-aliasing then keeps
        }
        if (in_tick_ && recording_to_ == TextureId::None) {
            tick_->Record(Tick::ApplyFocus{focus}, PassNow());
        }
    }

    void ClearShadowVolumes() override {
        if (in_tick_) {
            NeedOwnDepth(recording_to_);
            tick_->Record(Tick::ClearShadowVolumes{InInterfacePass()}, PassNow());
        }
    }

    // A path's ground (MeshDraw::path_map) laid softly over the ground under it, as a decal, in place of a hard cutout: blended by the coverage
    // draw2d.frag works out, writing no depth. Anything else as given.
    MeshDraw PathDraw(const MeshDraw &given) const {
        MeshDraw draw = given;
        if (!Pathed(draw)) {
            draw.path_map = TextureId::None;
            return draw;
        }
        draw.material.blend = Blend::Alpha;
        draw.material.alpha_test = AlphaTest::Always;
        draw.material.depth_write = false;
        return draw;
    }

    // A path's draw with its map there.
    bool Pathed(const MeshDraw &draw) const {
        return draw.path_map != TextureId::None && draw.material.albedo != TextureId::None && textures_.contains(draw.path_map);
    }

    void Draw(const MeshDraw &given) override {
        if (given.sway.on) {
            GustPixels(); // made here, on the game's thread, for the render thread's SwayFor to read
        }
        const MeshDraw   draw = PathDraw(given);
        const MeshFacts *mesh = LiveMesh(draw.mesh);
        if (!in_tick_ || mesh == nullptr || draw.index_count == 0) {
            return;
        }
        if (UsesDepth(draw.material)) {
            NeedOwnDepth(recording_to_);
        }
        Tick::MeshRecord record;
        record.draw = draw;
        record.classed = ClassOf(draw.material, false, Layer2D::World, false, MeshAlpha(draw.opacity * (draw.vertex_colors ? mesh->min_alpha : 1.0f)));
        record.scene_light = scene_light_;
        record.nearness = record.classed.draw_class == DrawClass::Opaque ? Nearness(EyeFrom(draw), mesh->bounds) : 0.0f; // only the opaque are sorted by it
        record.depth_key = Blended(record.classed) ? CentreDepth(Multiply(camera_.projection, EyeFrom(draw)), mesh->bounds) : 0.0f;
        if ((draw.foliage || draw.volume || draw.thin) && !mesh->bounds.Empty()) {
            record.plant_low = mesh->bounds.low;
            record.plant_high = mesh->bounds.high;
        }
        if (draw.refracts && !mesh->bounds.Empty()) {
            record.water_low = mesh->bounds.low; // its plane through the box's middle (WaterPlane), where it's flat enough
            record.water_high = mesh->bounds.high;
            record.water_near = CentreDepth(Multiply(camera_.projection, EyeFrom(draw)), mesh->bounds);
        }
        AddMesh(std::move(record));
        if (draw.grass_height > 0.0f && !grass_recorded_ && draw.mesh != grass_mesh_ && draw.mesh != grass_blades_mesh_) {
            grass_recorded_ = true;
            AddGrass(draw);
        }
    }

    // The ground grass, drawn once a tick after the first surface it grows on, in that surface's light, camera and target: a mesh the GPU fills
    // each frame (RunGrass), lit as leaves, its vertices' colours the ground's. Chronicle marks only the screen's world (outdoors, the ground
    // pass), so that's the screen; a ground drawn into a surface first would take the grass there.
    void AddGrass(const MeshDraw &ground) {
        if (grass_picture_ == TextureId::None) {
            grass_picture_ = CreateTexture({.name = "grass clump", .width = kGrassPictureSize, .height = kGrassPictureSize});
            const std::vector<std::uint8_t> pixels = GrassPicture();
            UpdateTexture(grass_picture_, 0, {0, 0, kGrassPictureSize, kGrassPictureSize}, pixels);
        }
        if (gust_field_ == TextureId::None) {
            gust_field_ = CreateTexture({.name = "gusts", .width = kGustSize, .height = kGustSize, .has_alpha = false});
            UpdateTexture(gust_field_, 0, {0, 0, kGustSize, kGustSize}, GustPixels());
        }
        if (grass_mesh_ == MeshId::None) {
            MakeGrassMesh();
        }
        MeshDraw grass = ground;
        grass.mesh = grass_mesh_;
        grass.key = kGrassKey;
        grass.still = true;
        grass.vertices_move = false;
        grass.rebuilt = false;
        grass.jump_distance = std::numeric_limits<float>::infinity();
        grass.transform = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        grass.local = grass.transform;
        grass.material.albedo = grass_picture_; // its vertices' colour the ground's, times the picture's blades
        grass.material.filter = Filter::Linear;
        grass.material.wrap_u = Wrap::Clamp;
        grass.material.wrap_v = Wrap::Clamp;
        grass.material.blend = Blend::Opaque;
        grass.material.alpha_test = AlphaTest::GreaterOrEqual; // a cutout: kept whole at a distance (kKeepCoverage)
        grass.material.alpha_reference = 0.5f;
        grass.material.missing_alpha = 1.0f;
        grass.material.black_is_clear = false;
        grass.material.ignore_texture_alpha = false;
        grass.material.cull = Cull::None;
        grass.material.depth_write = true;
        grass.material.writes_color = true;
        grass.material.shadow_volume = ShadowVolume::None;
        grass.material.emissive = {0.0f, 0.0f, 0.0f, 0.0f};
        grass.opacity = 1.0f;
        grass.vertex_colors = true;
        grass.vertex_occlusion = true;
        grass.foliage = true;
        grass.casts_shadow = false;
        grass.cast_up = {};
        grass.shelters = false;
        grass.grass_height = 0.0f;
        grass.shadow_only = false;
        grass.uv_source = UvSource::Mesh;
        grass.refracts = false;
        grass.water_pattern = TextureId::None;
        grass.detail_normal = TextureId::None;
        grass.detail_occlusion = TextureId::None;
        grass.specular = kGrassSpecular;
        grass.roughness = kGrassRoughness;
        grass.roughness_map = false;
        grass.first_index = 0;
        grass.index_count = kMostBlades * kBladeIndices;
        Draw(grass);
        if (!tick_->meshes.empty() && tick_->meshes.back().draw.mesh == grass_mesh_) {
            tick_->meshes.back().grass = true;
        }
        // The thin blades: solid, no picture (white, so their vertices' colour is the ground's), so what they hide isn't shaded at all.
        MeshDraw blades = grass;
        blades.mesh = grass_blades_mesh_;
        blades.key = kThinGrassKey;
        blades.material.albedo = white_;
        blades.material.alpha_test = AlphaTest::Always;
        blades.index_count = kMostThinBlades * kThinIndices;
        Draw(blades);
        if (!tick_->meshes.empty() && tick_->meshes.back().draw.mesh == grass_blades_mesh_) {
            tick_->meshes.back().grass = true;
        }
    }

    // The grass's mesh: its vertices and where the frame before drew them, which grass.comp writes, and its blades' indices, which don't change.
    void MakeGrassMesh() {
        const std::scoped_lock gpu(gpu_lock_);
        constexpr std::uint32_t kVertices = kMostBlades * kBladeVertices;
        Mesh mesh;
        mesh.vertices = gpu_.MakeBuffer(static_cast<VkDeviceSize>(kVertices) * sizeof(GpuVertex3D), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                        Gpu::Placement::Device);
        mesh.previous = gpu_.MakeBuffer(static_cast<VkDeviceSize>(kVertices) * 3 * sizeof(float), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                        Gpu::Placement::Device);
        mesh.vertex_count = kVertices;
        std::vector<std::uint32_t> indices(static_cast<std::size_t>(kMostBlades) * kBladeIndices);
        for (std::uint32_t blade = 0; blade < kMostBlades; blade++) {
            const std::uint32_t first = blade * kBladeVertices;
            const std::array<std::uint32_t, kBladeIndices> one = {first, first + 1, first + 2, first + 1, first + 3, first + 2,
                                                                  first + 4, first + 5, first + 6, first + 5, first + 7, first + 6};
            std::ranges::copy(one, indices.begin() + static_cast<std::ptrdiff_t>(blade * kBladeIndices));
        }
        mesh.indices = gpu_.MakeBuffer(indices.size() * sizeof(std::uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, Gpu::Placement::Device);
        Fill(mesh.indices.buffer, indices.data(), indices.size() * sizeof(std::uint32_t));
        // Copied from, for DC_GRASS_TRACE's count (CollectGrassCount).
        constexpr VkBufferUsageFlags kIndirect =
            VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        grass_draw_ = gpu_.MakeBuffer(sizeof(VkDrawIndexedIndirectCommand), kIndirect, Gpu::Placement::Device);
        const auto id = static_cast<MeshId>(++next_mesh_);
        meshes_[id] = mesh;
        // Anywhere round the camera: never left out for lying outside the view.
        Bounds anywhere;
        anywhere.Add({-1e9f, -1e9f, -1e9f});
        anywhere.Add({1e9f, 1e9f, 1e9f});
        known_meshes_[id] = {kVertices, 1.0f, anywhere};
        grass_mesh_ = id;

        // The thin blades' records (mesh.vert's PULLED builds each blade's five corners from its own), not their vertices.
        constexpr std::uint32_t kThin = kMostThinBlades * kThinVertices;
        Mesh blades;
        blades.vertices = gpu_.MakeBuffer(static_cast<VkDeviceSize>(kMostThinBlades) * kThinRecordBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, Gpu::Placement::Device);
        blades.vertex_count = kThin;
        std::vector<std::uint32_t> thin(static_cast<std::size_t>(kMostThinBlades) * kThinIndices);
        for (std::uint32_t blade = 0; blade < kMostThinBlades; blade++) {
            const std::uint32_t first = blade * kThinVertices;
            const std::array<std::uint32_t, kThinIndices> one = {first, first + 1, first + 2, first + 1, first + 3, first + 2, first + 2, first + 3, first + 4};
            std::ranges::copy(one, thin.begin() + static_cast<std::ptrdiff_t>(blade * kThinIndices));
        }
        blades.indices = gpu_.MakeBuffer(thin.size() * sizeof(std::uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, Gpu::Placement::Device);
        Fill(blades.indices.buffer, thin.data(), thin.size() * sizeof(std::uint32_t));
        grass_blades_draw_ = gpu_.MakeBuffer(sizeof(VkDrawIndexedIndirectCommand), kIndirect, Gpu::Placement::Device);
        const auto thin_id = static_cast<MeshId>(++next_mesh_);
        meshes_[thin_id] = blades;
        known_meshes_[thin_id] = {kThin, 1.0f, anywhere};
        grass_blades_mesh_ = thin_id;
    }

    void Draw(const Draw2D &draw) override {
        if (!in_tick_ || draw.vertices.empty()) {
            return;
        }
        if (UsesDepth(draw.material)) {
            NeedOwnDepth(recording_to_);
        }
        Tick::FlatRecord record;
        record.primitive = draw.primitive;
        record.material = draw.material;
        record.material.albedo = Sampled(draw.material.albedo);
        record.layer = draw.layer;
        record.anchor = draw.anchor;
        record.follows_interface_size = draw.follows_interface_size;
        record.over_the_window = draw.over_the_window;
        record.classed = ClassOf(draw.material, true, draw.layer, draw.over_the_window, LeastAlpha(draw.vertices));
        record.of_screen = screen_pictures_.contains(record.material.albedo);
        if (record.of_screen && recording_to_ != TextureId::None) {
            screen_pictures_.insert(recording_to_); // drawn from one, a surface is a picture of the screen too
        }
        record.interface_target = OnInterfaceTarget(record);
        record.interface_depth = InInterfacePass() && !record.interface_target && UsesDepth(record.material);
        record.scene = draw.material.depth_test != DepthTest::Always ? scene_ : -1;
        if (Blended(record.classed)) {
            float sum = 0.0f;
            for (const Vertex2D &vertex : draw.vertices) {
                sum += vertex.depth;
            }
            const float mean = sum / static_cast<float>(draw.vertices.size());
            record.depth_key = std::isnan(mean) ? 0.0f : mean;
        }
        record.first_vertex = static_cast<std::uint32_t>(tick_->flat_vertices.size());
        record.vertex_count = static_cast<std::uint32_t>(draw.vertices.size());
        tick_->flat_vertices.insert(tick_->flat_vertices.end(), draw.vertices.begin(), draw.vertices.end());
        tick_->flats.push_back(std::move(record));
        tick_->Record(Tick::Flat{static_cast<std::uint32_t>(tick_->flats.size() - 1)}, PassNow());
    }

    void Draw(std::span<const Vertex3D> vertices, std::span<const std::uint32_t> indices, const MeshDraw &given) override {
        const MeshDraw draw = PathDraw(given);
        if (!in_tick_ || draw.index_count == 0) {
            return;
        }
        if (UsesDepth(draw.material)) {
            NeedOwnDepth(recording_to_);
        }
        Tick::MeshRecord record;
        record.draw = draw;
        record.classed = ClassOf(draw.material, false, Layer2D::World, false, MeshAlpha(draw.opacity * (draw.vertex_colors ? LeastAlpha(vertices) : 1.0f)));
        record.scene_light = scene_light_;
        record.nearness = record.classed.draw_class == DrawClass::Opaque ? Nearness(EyeFrom(draw), BoundsOf(vertices)) : 0.0f;
        record.depth_key = Blended(record.classed) ? CentreDepth(Multiply(camera_.projection, EyeFrom(draw)), BoundsOf(vertices)) : 0.0f;
        record.immediate = true;
        if (draw.refracts) {
            WaterBox(vertices, &record);
            record.water_near = CentreDepth(Multiply(camera_.projection, EyeFrom(draw)), BoundsOf(vertices));
        }
        record.first_vertex = static_cast<std::uint32_t>(tick_->vertices.size());
        record.vertex_count = static_cast<std::uint32_t>(vertices.size());
        record.first_index = static_cast<std::uint32_t>(tick_->indices.size());
        record.index_count = static_cast<std::uint32_t>(indices.size());
        tick_->vertices.insert(tick_->vertices.end(), vertices.begin(), vertices.end());
        tick_->indices.insert(tick_->indices.end(), indices.begin(), indices.end());
        AddMesh(std::move(record));
    }

    // Water's box for its plane: flat along one of its axes but for its ripples, and there at its rest, the height most of its points keep: the
    // median.
    static void WaterBox(std::span<const Vertex3D> vertices, Tick::MeshRecord *record) {
        const Bounds box = BoundsOf(vertices);
        if (box.Empty()) {
            return;
        }
        const std::array<float, 3> extent = {box.high.x - box.low.x, box.high.y - box.low.y, box.high.z - box.low.z};
        const std::size_t          axis = static_cast<std::size_t>(std::ranges::min_element(extent) - extent.begin());
        if (!(std::ranges::max(extent) > 0.0f) || extent[axis] > std::ranges::max(extent) * kWaterFlatness) {
            return;
        }
        std::vector<float> along;
        along.reserve(vertices.size());
        for (const Vertex3D &vertex : vertices) {
            along.push_back(axis == 0 ? vertex.position.x : axis == 1 ? vertex.position.y : vertex.position.z);
        }
        std::ranges::nth_element(along, along.begin() + static_cast<std::ptrdiff_t>(along.size() / 2));
        const float rest = along[along.size() / 2];
        record->water_low = box.low;
        record->water_high = box.high;
        (axis == 0 ? record->water_low.x : axis == 1 ? record->water_low.y : record->water_low.z) = rest;
        (axis == 0 ? record->water_high.x : axis == 1 ? record->water_high.y : record->water_high.z) = rest;
    }

    void BeginTick() override {
        if (in_tick_) {
            return; // the game can leave a tick without ending it, and carries on with it
        }
        if (!host_.paced) {
            tick_->Reset();
        }
        recording_to_ = TextureId::None;
        scene_ = -1;
        target_scenes_.clear();
        grass_recorded_ = false;
        in_tick_ = true;
        // Paused, the gusts' clock stands still (the last tick's wind held), so nothing sways on or jumps when play goes on.
        if (!wind_held_) {
            ++wind_ticks_;
        }
        tick_->wind_time = static_cast<double>(wind_ticks_) / (host_.tick_rate > 0.0 ? host_.tick_rate : 60.0);
        tick_->wind_held = wind_held_;
    }

    void EndTick() override {
        if (!in_tick_) {
            return;
        }
        EndStep();
        in_tick_ = false;
        PassStretches(*tick_, last_passes_);
        ReportSteps(*tick_, last_steps_);
        CountDownDoomed();
        tick_->layout = layout_;
        if (wanted_width_ != shaped_width_ || wanted_height_ != shaped_height_ || layout_.fit != shaped_fit_ || window_width_ != shaped_window_width_ ||
            window_height_ != shaped_window_height_) {
            tick_->reshape = Tick::Reshape{wanted_width_, wanted_height_, layout_.fit, window_width_, window_height_};
            shaped_width_ = wanted_width_;
            shaped_height_ = wanted_height_;
            shaped_fit_ = layout_.fit;
            shaped_window_width_ = window_width_;
            shaped_window_height_ = window_height_;
        }
        tick_->forget_places = forget_places_;
        forget_places_ = false;
        if (!host_.paced) {
            const std::scoped_lock gpu(gpu_lock_);
            tick_ = Advance(tick_);
            return;
        }
        std::unique_lock hand(hand_lock_);
        WaitForRenderThread(hand);
        pending_ = tick_;
        tick_ = spare_;
        spare_ = nullptr;
        tick_->Reset();
        tick_clock_.NoteTick(Now());
        hand.unlock();
        hand_changed_.notify_all();
    }

    void Resize(std::uint32_t width, std::uint32_t height) override {
        // Nothing to draw on while minimised, and what's there stays. Past what the GPU can make, the last size stays too.
        if (width != 0 && height != 0 && width <= gpu_.LargestImage() && height <= gpu_.LargestImage()) {
            window_width_ = width;
            window_height_ = height;
            Scaled(width, height, &wanted_width_, &wanted_height_);
        }
    }

    MemoryRoom Room() const {
        const Gpu::HeapRoom room = gpu_.Room();
        return {.heap = room.size, .budget = room.budget, .window_width = window_width_, .window_height = window_height_};
    }

    void SetRenderScale(float scale) {
        render_scale_ = scale;
        Scaled(window_width_, window_height_, &wanted_width_, &wanted_height_);
    }

    // The picture's size for a window's, by the render scale: a quarter to 2, then less until it fits what the GPU can make and 8K. Below 1 the picture
    // is drawn smaller and the output scales it up; supersampled, the limits never take it below the window's own size.
    void Scaled(std::uint32_t window_width, std::uint32_t window_height, std::uint32_t *width, std::uint32_t *height) const {
        const float asked = render_scale_.load();
        float       scale = std::isfinite(asked) ? std::clamp(asked, kLeastRenderScale, 2.0f) : 1.0f;
        const double largest = gpu_.LargestImage();
        scale = static_cast<float>(std::min<double>({scale, largest / std::max(window_width, 1u), largest / std::max(window_height, 1u),
                                                      std::sqrt(kMostScaledPixels / std::max(static_cast<double>(window_width) * window_height, 1.0))}));
        scale = std::max(scale, asked >= 1.0f ? 1.0f : kLeastRenderScale);
        *width = std::max(1u, static_cast<std::uint32_t>(std::lround(window_width * scale)));
        *height = std::max(1u, static_cast<std::uint32_t>(std::lround(window_height * scale)));
    }

    void SetLayout(const FrameLayout &layout) override { layout_ = layout; }

    void CutMotion() override {
        if (in_tick_) {
            tick_->cut = true;
        }
        forget_places_ = true;
    }

    void CutCameraMotion() override {
        if (in_tick_) {
            tick_->camera_cut = true;
        }
    }

    void DrawBetweenTicks(float moment) override {
        if (in_tick_) {
            return;
        }
        Settle();
        const std::scoped_lock drawing(drawing_lock_);
        const std::scoped_lock gpu(gpu_lock_);
        DrawMoment(moment, !host_.paced);
    }

    void          SetInterpolation(bool interpolate) { interpolate_.store(interpolate); }
    void          SetPresentMode(PresentMode mode) { present_mode_.store(mode); }
    void          SetDisplayOutput(DisplayOutput output) { display_output_.store(output); }
    void          SetHdrBrightness(float paper_white, float peak) {
        paper_white_.store(paper_white);
        peak_brightness_.store(peak);
    }
    void          SetHdrPatches(std::span<const HdrPatch> patches) {
        if (patches.size() > kMostHdrPatches) {
            throw std::invalid_argument(std::format("{} HDR patches, past the {} that can be shown", patches.size(), kMostHdrPatches));
        }
        const std::scoped_lock patching(patches_lock_);
        patches_.assign(patches.begin(), patches.end());
    }
    void          SetFrameLimit(double frames_per_second) { frame_limit_.store(frames_per_second); }
    std::vector<PassStretch> TickPasses() const { return last_passes_; }
    std::vector<StepReport>  TickSteps() const { return last_steps_; }

    static void ReportSteps(const Tick &tick, std::vector<StepReport> &out) {
        out.clear();
        for (const Tick::StepRecord &step : tick.steps) {
            out.push_back({.step = step.step,
                           .commands = step.end - step.first,
                           .reads_screen = step.reads.screen,
                           .reads_screen_depth = step.reads.screen_depth,
                           .writes_screen = step.writes.screen,
                           .writes_screen_depth = step.writes.screen_depth,
                           .textures_read = static_cast<std::uint32_t>(step.reads.textures.size()),
                           .textures_written = static_cast<std::uint32_t>(step.writes.textures.size())});
        }
    }
    std::vector<ClassTally>  TakeClassTally() {
        std::vector<ClassTally> tally;
        for (const auto &[key, draws] : class_tally_) {
            tally.push_back({.pass = std::get<0>(key), .draw_class = std::get<1>(key), .rule = std::get<2>(key), .draws = draws});
        }
        class_tally_.clear();
        return tally;
    }
    void          SetAnisotropy(int samples) { anisotropy_.store(samples); }
    void          SetAntiAliasing(AntiAliasing mode) { anti_aliasing_.store(mode); }
    bool          FsrAvailable() const { return fsr_ready_.load(); }
    void          SetPlanarReflections(bool planar) { planar_.store(planar); }
    void          SetShadowMapSize(std::uint32_t size) { shadow_size_wanted_.store(size); }
    void          SetVegetationDistance(int distance) { vegetation_distance_.store(std::clamp(distance, 0, 2)); }
    void          SetAmbientOcclusion(bool on) { occlusion_wanted_.store(on); }
    void          SetBloom(float bloom) { bloom_wanted_.store(bloom); }
    void          SetWaterClarity(float clarity) { clarity_wanted_.store(clarity); }
    void          SetPointLights(std::uint32_t lights) { lights_wanted_.store(lights); }
    void          SetTickRate(double ticks_per_second) {
        const std::scoped_lock hand(hand_lock_);
        tick_clock_.SetTickLength(1.0 / ticks_per_second);
    }
    std::uint64_t FramesShown() const { return frames_shown_.load(); }

    PaceReport TakePace() {
        const std::scoped_lock hand(hand_lock_);
        PaceReport             report = pace_;
        report.display_timing = (gpu_.CanWaitForPresent() && gpu_.HoldsFrames()) || gpu_.TimesPresents();
        report.targeted = gpu_.TimesPresents() && schedule_seen_.ready;
        report.lead = report.targeted ? schedule_seen_.lead * 1000.0 : 0.0;
        report.held = tick_clock_.Held() - reported_.held;
        report.missed = Missed() - reported_.missed;
        report.late_sent = std::exchange(late_sent_, 0);
        report.late_window = std::exchange(late_window_, 0);
        report.late_done = std::exchange(late_done_, 0);
        report.late_in_time = std::exchange(late_in_time_, 0);
        report.least_spare = report.late_in_time != 0 ? least_spare_ * 1000.0 : 0.0;
        report.frames -= reported_.frames;
        report.ticks -= reported_.ticks;
        report.variable = display_.Variable();
        report.frames_ahead = frames_ahead_;
        report.workers = workers_.Threads();
        const std::uint64_t late = pipelines_.MadeLate();
        report.late_pipelines = late - reported_late_pipelines_;
        reported_late_pipelines_ = late;
        {
            const std::scoped_lock times_hand(gpu_times_lock_);
            GpuTimes              &gpu = report.gpu;
            gpu.measured = gpu_.TimestampBits() != 0;
            gpu.frames = gpu_frames_;
            if (gpu_frames_ != 0) {
                const auto frames = static_cast<double>(gpu_frames_);
                gpu.mean_frame = gpu_frame_ / frames;
                gpu.worst_frame = gpu_worst_;
                for (std::size_t i = 0; i < gpu_pass_.size(); i++) {
                    gpu.mean_pass[i] = gpu_pass_[i] / frames;
                }
                gpu.mean_finish = gpu_finish_ / frames;
                gpu.mean_shadows = gpu_before_[0] / frames;
                gpu.mean_occlusion = gpu_before_[1] / frames;
                gpu.mean_reflection = gpu_before_[2] / frames;
                gpu.mean_probe = gpu_before_[3] / frames;
            }
            gpu.clock_read = gpu_clock_read_.load();
            if (gpu_queued_frames_ != 0) {
                gpu.mean_queued = gpu_queued_ / static_cast<double>(gpu_queued_frames_);
                gpu.most_queued = gpu_queued_most_;
            }
            gpu_queued_ = gpu_queued_most_ = 0.0;
            gpu_queued_frames_ = 0;
            gpu_frames_ = 0;
            gpu_frame_ = gpu_worst_ = gpu_finish_ = 0.0;
            gpu_pass_.fill(0.0);
            gpu_before_.fill(0.0);
        }
        report.memory = gpu_.TakeMemoryInUse();
        report.mean_frame_work = report.frames != 0 ? frame_work_ * 1000.0 / static_cast<double>(report.frames) : 0.0;
        report.mean_frame_wait = report.frames != 0 ? frame_wait_ * 1000.0 / static_cast<double>(report.frames) : 0.0;
        report.mean_tick_work = report.ticks != 0 ? tick_work_ * 1000.0 / static_cast<double>(report.ticks) : 0.0;
        report.mean_link_work = report.ticks != 0 ? link_work_ * 1000.0 / static_cast<double>(report.ticks) : 0.0;
        frame_work_ = frame_wait_ = tick_work_ = link_work_ = 0.0;
        reported_ = {.frames = pace_.frames, .ticks = pace_.ticks, .held = tick_clock_.Held(), .missed = Missed()};
        if (!intervals_.empty()) {
            std::vector<float> sorted = intervals_;
            std::ranges::sort(sorted);
            double sum = 0.0;
            for (const float interval : sorted) {
                sum += interval;
            }
            report.mean_interval = sum / static_cast<double>(sorted.size());
            report.worst_interval = sorted.back();
            const std::size_t slowest = sorted.size() / 100 + 1;
            double            tail = 0.0;
            for (std::size_t i = sorted.size() - slowest; i < sorted.size(); i++) {
                tail += sorted[i];
            }
            report.slowest_1_percent = tail / static_cast<double>(slowest);
            intervals_.clear();
        }
        return report;
    }

    std::vector<std::uint8_t> Read(std::uint32_t *width, std::uint32_t *height, std::optional<float> moment = std::nullopt, DisplayOutput sent = DisplayOutput::Sdr) {
        *width = *height = 0;
        if (in_tick_) {
            return {};
        }
        Settle();
        const std::scoped_lock drawing(drawing_lock_);
        const std::scoped_lock gpu(gpu_lock_);
        if (!has_picture_) {
            return {};
        }
        // A moment drawn to be read goes out as a frame shown would (OutputInOne), its scene and interface held for the read's own output.
        reading_in_one_ = true;
        struct Done {
            bool &reading;
            ~Done() { reading = false; }
        } done{reading_in_one_};
        if (moment) {
            DrawMoment(*moment, !host_.paced);
        } else if (last_drawn_lean_ && newest_ != nullptr) {
            PlayLeanTicksScreen(); // the last frame drawn left the screen alone: the tick's picture, drawn now
        }
        CloseOpenFrame();
        vkDeviceWaitIdle(gpu_.Device());
        const VkFormat        format = sent == DisplayOutput::Hdr10 ? VK_FORMAT_A2B10G10R10_UNORM_PACK32 : sent == DisplayOutput::ScRgb ? VK_FORMAT_R16G16B16A16_SFLOAT : kReadFormat;
        const VkColorSpaceKHR space = sent == DisplayOutput::Hdr10 ? VK_COLOR_SPACE_HDR10_ST2084_EXT : sent == DisplayOutput::ScRgb ? VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT : VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        // At the window's size: a picture drawn larger is filtered down to it, as the window's is.
        const VkDeviceSize    bytes = static_cast<VkDeviceSize>(out_width_) * out_height_ * (sent == DisplayOutput::ScRgb ? 8 : 4);
        Buffer                readback = gpu_.MakeBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, Gpu::Placement::Readback);
        Image                 output = gpu_.MakeImage(out_width_, out_height_, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, format);
        gpu_.OneShot([&](VkCommandBuffer commands) {
            Barrier(commands, output.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0,
                    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
            if (last_drawn_in_one_) {
                DrawOutput(commands, target_, VK_IMAGE_LAYOUT_GENERAL, output.view, format, space, {out_width_, out_height_}, false, held_layered_ ? &interface_ : nullptr,
                           held_sharpen_);
            } else {
                DrawOutput(commands, finished_on_window_ ? window_ : target_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, output.view, format, space, {out_width_, out_height_});
            }
            Barrier(commands, output.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
            VkBufferImageCopy copy = {};
            copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.imageExtent = {out_width_, out_height_, 1};
            vkCmdCopyImageToBuffer(commands, output.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &copy);
            CopiesDone(commands, VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
        });
        const auto *data = static_cast<const std::uint8_t *>(readback.mapped);
        std::vector<std::uint8_t> pixels(data, data + bytes);
        gpu_.DestroyBuffer(readback);
        gpu_.DestroyImage(output);
        *width = out_width_;
        *height = out_height_;
        return pixels;
    }

    MotionPicture ReadMotionPicture() {
        MotionPicture picture;
        if (in_tick_) {
            return picture;
        }
        Settle();
        const std::scoped_lock drawing(drawing_lock_);
        const std::scoped_lock gpu(gpu_lock_);
        if (!motion_ || !has_picture_) { // motion_ is the render thread's, read once it's settled
            return picture;
        }
        CloseOpenFrame();
        vkDeviceWaitIdle(gpu_.Device());
        const VkDeviceSize pixels = static_cast<VkDeviceSize>(target_width_) * target_height_;
        Buffer             motion = gpu_.MakeBuffer(pixels * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, Gpu::Placement::Readback);
        Buffer             reactive = gpu_.MakeBuffer(pixels, VK_BUFFER_USAGE_TRANSFER_DST_BIT, Gpu::Placement::Readback);
        gpu_.OneShot([&](VkCommandBuffer commands) {
            VkBufferImageCopy copy = {};
            copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.imageExtent = {target_width_, target_height_, 1};
            for (const auto &[image, buffer] : {std::pair{&motion_image_, &motion}, std::pair{&reactive_image_, &reactive}}) {
                Barrier(commands, image->image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT,
                        VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
                vkCmdCopyImageToBuffer(commands, image->image, VK_IMAGE_LAYOUT_GENERAL, buffer->buffer, 1, &copy);
            }
            CopiesDone(commands, VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
        });
        const auto *halves = static_cast<const std::uint16_t *>(motion.mapped);
        const auto *bytes = static_cast<const std::uint8_t *>(reactive.mapped);
        picture.motion.resize(pixels * 2);
        picture.reactive.resize(pixels);
        for (VkDeviceSize i = 0; i < pixels * 2; i++) {
            picture.motion[i] = HalfToFloat(halves[i]);
        }
        for (VkDeviceSize i = 0; i < pixels; i++) {
            picture.reactive[i] = static_cast<float>(bytes[i]) / 255.0f;
        }
        gpu_.DestroyBuffer(motion);
        gpu_.DestroyBuffer(reactive);
        picture.width = target_width_;
        picture.height = target_height_;
        picture.continues = frame_continues_;
        return picture;
    }

private:
    static float HalfToFloat(std::uint16_t half) {
        const int   exponent = (half >> 10) & 0x1F;
        const int   mantissa = half & 0x3FF;
        const float sign = (half & 0x8000) != 0 ? -1.0f : 1.0f;
        if (exponent == 0) {
            return sign * std::ldexp(static_cast<float>(mantissa), -24);
        }
        if (exponent == 31) {
            return mantissa == 0 ? sign * INFINITY : NAN;
        }
        return sign * std::ldexp(static_cast<float>(mantissa | 0x400), exponent - 25);
    }

    struct Mesh {
        Buffer      vertices;
        Buffer      indices;
        std::size_t vertex_count = 0;
        Buffer      rest;       // skinned: its vertices at rest, which every pose starts from
        Buffer      influences; // skinned: each vertex's joints and weights (skin.comp's Influence)
        std::vector<Mat4> inverse_binds; // skinned: each joint's, from the mesh's space to the joint's at rest
        std::vector<std::int32_t> parents; // skinned: each joint's parent among them, -1 for none, before it
        Buffer      targets;      // skinned, with morph targets (MorphMesh): each target's offset for each vertex, as vec4s
        std::uint32_t target_count = 0;
        Buffer      previous; // with motion, once posed: where the frame shown before drew its vertices, laid out as vertices is
        std::uint8_t fresh = 0; // frames that count still to keep it for: written in this one or the one before, it may have moved
    };

    struct DepthRead {
        std::uint32_t slot = 0;
        std::uint32_t texels = 0;
    };

    struct Frame {
        VkCommandBuffer commands = VK_NULL_HANDLE;
        VkFence         done = VK_NULL_HANDLE;
        VkSemaphore     acquired = VK_NULL_HANDLE;
        Buffer          vertices;
        Buffer          objects;
        Buffer          point_lights; // PointLightHeader, the lights and their clusters
        // A lean playing's own (paced, VulkanHost::lean_ticks): the frame it leaves open goes on with the shown frame's playing, which writes its
        // constants before the GPU has read the lean playing's.
        Buffer          lean_objects;
        Buffer          lean_point_lights;
        Buffer          uploads;
        Buffer          pixels;
        VkDeviceSize    pixels_size = 0;
        Buffer          depth_reads; // made when first needed: most of the game never asks
        std::vector<DepthRead> depth_waiting;
        Buffer          shelter_read; // the wind's shelter map, read back (RenderShelter); made when first drawn
        Buffer          grass_levels; // grass.comp's settings, a GrassLevel for each level of the ground map (RunGrass); made when first needed
        Buffer          grass_count;  // DC_GRASS_TRACE: how many indices it drew, read back
        Buffer          trail_pushes; // trail.comp's head and the tick's pushes (RunTrail); made when first needed
        bool            grass_counting = false;
        std::optional<ShelterPlace> shelter_waiting;
        std::vector<Image> retired;
        std::vector<Buffer> retired_buffers;
        VkQueryPool     timestamps = VK_NULL_HANDLE; // none where the GPU can't time its work
        std::uint32_t   stamped = 0;
        std::uint64_t   serial = 0;       // counting every frame sent to the GPU
        std::uint64_t   present = 0;      // the present it went to the window with, or 0
        double          submitted = 0.0;  // when it was sent to the GPU
        double          handed = 0.0;     // when it was handed to the display
        double          acquire_wait = 0.0; // how long it waited for the window's image
        double          fence_wait = 0.0;   // and for the GPU to finish this frame's last use
        std::array<std::uint8_t, kMostTimestamps> spans{}; // what the time from each timestamp to the next counts towards
    };

    void ClearNewTexture(VkCommandBuffer commands, const Image &image) {
        // A compressed one can't be cleared: it's readied as it is, its uploads following in the same tick.
        if (image.compressed) {
            Barrier(commands, image.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT, image.levels);
            return;
        }
        Barrier(commands, image.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                VK_ACCESS_2_TRANSFER_WRITE_BIT, image.levels);
        const VkClearColorValue       nothing = {};
        const VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, image.levels, 0, 1};
        vkCmdClearColorImage(commands, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &nothing, 1, &range);
        Barrier(commands, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT, image.levels);
    }

    // A surface's image, which ClearNewSurface readies before anything uses it. Its own depth, where it wants one, can wait until something needs it
    // (NeedOwnDepth), where a pass can have none: at 4K each is as large as the picture, and the game's effects, drawn flat, never use theirs.
    Image MakeSurfaceImage(const Placement &placement, bool has_alpha, bool own_depth, bool defer_depth = false) {
        Image image = gpu_.MakeImage(placement.width, placement.height, 1,
                                          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                              (host_.linear ? VK_IMAGE_USAGE_STORAGE_BIT : 0u), // finished and undone in place (Convert)
                                          kSceneFormat);
        static_cast<Placement &>(image) = placement;
        image.surface = true;
        image.has_alpha = has_alpha;
        if (own_depth && defer_depth && gpu_.RendersWithoutDepth()) {
            image.depth_deferred = true;
        } else if (own_depth) {
            gpu_.MakeDepth(image.width, image.height, &image.depth, &image.depth_allocation, &image.depth_view);
        }
        return image;
    }

    // Depth for a surface that has wanted it until now, cleared before the frame that uses it.
    void NeedOwnDepth(TextureId id) {
        TextureFacts *facts = known_textures_.contains(id) ? &known_textures_.at(id) : nullptr;
        if (facts == nullptr || !facts->depth_deferred) {
            return;
        }
        facts->depth_deferred = false;
        const std::scoped_lock gpu(gpu_lock_);
        Image &image = textures_.at(id);
        gpu_.MakeDepth(image.width, image.height, &image.depth, &image.depth_allocation, &image.depth_view);
        image.depth_deferred = false;
        if (host_.paced) {
            uncleared_depths_.push_back(id);
        } else {
            gpu_.OneShot([&](VkCommandBuffer commands) { ClearNewDepth(commands, image); });
        }
    }

    Image MakeSurface(const Placement &placement, bool has_alpha, bool own_depth, bool defer_depth = false) {
        Image image = MakeSurfaceImage(placement, has_alpha, own_depth, defer_depth);
        gpu_.OneShot([&](VkCommandBuffer commands) { ClearNewSurface(commands, image); });
        return image;
    }

    // Black, with far depth where it has its own, in the layouts drawing expects.
    void ClearNewSurface(VkCommandBuffer commands, const Image &image) {
        Barrier(commands, image.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
        VkClearColorValue black = {{0.0f, 0.0f, 0.0f, 1.0f}};
        VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(commands, image.image, VK_IMAGE_LAYOUT_GENERAL, &black, 1, &range);
        CopiesDone(commands);
        ClearNewDepth(commands, image);
    }

    // Far, in the layout drawing expects, where the image has depth of its own.
    void ClearNewDepth(VkCommandBuffer commands, const Image &image) {
        if (image.depth != VK_NULL_HANDLE) {
            Barrier(commands, image.depth, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                    VK_ACCESS_2_TRANSFER_WRITE_BIT, 1, kDepthAspects);
            const VkClearDepthStencilValue far = {0.0f, 0}; // reverse depth: 0 is far
            const VkImageSubresourceRange  depth_range = {kDepthAspects, 0, 1, 0, 1};
            vkCmdClearDepthStencilImage(commands, image.depth, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &far, 1, &depth_range);
            Barrier(commands, image.depth, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                    VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, 1, kDepthAspects);
        }
    }

    static VkFilter ToFilter(Filter filter) { return filter == Filter::Nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR; }

    // Where a frame drawn between ticks stands. None for a tick's own first playing.
    struct Moment {
        float at = 1.0f;
        bool  moving = false; // false draws the last tick as it ended
    };

    // A stand-in a frame drawn between ticks uses for a texture or surface, so that what the last tick left in it stays for the next.
    struct Twin {
        Image image;
        bool  active = false;
        bool  of_screen = false; // what was last put in it this frame is a picture of this frame's screen
        std::uint64_t made_in = 0; // the tick whose frame between ticks last wrote it
    };

    // What the game's thread knows of a texture.
    struct TextureFacts {
        std::uint32_t width = 0; // in pixels
        std::uint32_t height = 0;
        std::uint32_t logical_width = 0; // in texels, as draws and copies give it
        std::uint32_t logical_height = 0;
        std::uint32_t levels = 1;
        bool          surface = false;
        bool          own_depth = false;
        bool          depth_deferred = false; // own depth wanted and not made yet
        AlphaFacts    alpha = {};     // what its pixels hold, for classing draws: known once every level has had a whole picture
        AlphaFacts    seen = {};      // every update's pixels, merged
        std::uint32_t whole_levels = 0; // a bit for each level that's had a whole picture since the texture was made or copied into
        bool          has_alpha = true;
        TextureFormat format = TextureFormat::Rgba8;
        bool          unpacked = false; // compressed, on a GPU without BC formats: held as RGBA, each update unpacked
    };

    struct MeshFacts {
        std::size_t vertices = 0;
        float       min_alpha = 1.0f; // the least vertex alpha it has held
        Bounds      bounds;           // every point it has held
        std::vector<Mat4> inverse_binds; // skinned: as Mesh's, for the box a pose can reach
        Bounds      rest;             // skinned: its vertices at rest
        std::uint32_t targets = 0;    // with morph targets: how many
        Vec3        morph_low{};      // and the least and most of their offsets, each way, for the box a weighed pose can reach
        Vec3        morph_high{};
    };

    const TextureFacts *LiveTexture(TextureId id) const {
        const auto found = known_textures_.find(id);
        return found == known_textures_.end() ? nullptr : &found->second;
    }

    const MeshFacts *LiveMesh(MeshId id) const {
        const auto found = known_meshes_.find(id);
        return found == known_meshes_.end() ? nullptr : &found->second;
    }

    // A texture destroyed earlier in the tick draws as no texture, as it would have had the tick been drawn as it went.
    TextureId Sampled(TextureId texture) const { return LiveTexture(texture) != nullptr ? texture : TextureId::None; }

    // As mesh.vert holds it, before the texel's alpha multiplies it.
    static float MeshAlpha(float alpha) { return std::clamp(alpha, 0.0f, 255.0f / 128.0f); }

    template <typename Vertex>
    static float LeastAlpha(std::span<const Vertex> vertices) {
        float least = 1.0f;
        for (const Vertex &vertex : vertices) {
            least = std::min(least, vertex.color.a);
        }
        return least;
    }

    // A texture starts clear, at every level, so what it holds is only known once each level has had a whole picture. Until then it's taken to be unseen.
    static void NoteAlpha(TextureFacts &facts, std::uint32_t level, const TexelRect &rect, std::span<const std::uint8_t> pixels) {
        Merge(facts.seen, ScanAlpha(pixels));
        const std::uint32_t width = std::max(facts.width >> level, 1u);
        const std::uint32_t height = std::max(facts.height >> level, 1u);
        if (rect.x == 0 && rect.y == 0 && rect.width == width && rect.height == height && level < 32) {
            facts.whole_levels |= 1u << level;
        }
        const std::uint32_t every = facts.levels >= 32 ? ~0u : (1u << facts.levels) - 1u;
        facts.alpha = facts.seen;
        facts.alpha.known = facts.seen.known && (facts.whole_levels & every) == every;
    }

    // The interface's 2D goes to a target of its own when that target, laid over the screen, gives what drawing onto the screen would. Draws using depth, and
    // the title, opening and attract movie, which are whole pictures and read their own alpha back, stay on the screen.
    bool OnInterfaceTarget(const Tick::FlatRecord &record) const {
        const Material &material = record.material;
        return recording_to_ == TextureId::None && record.classed.draw_class == DrawClass::Interface && Pipelines::InterfaceHolds(material.blend) &&
               material.depth_test == DepthTest::Always && !material.depth_write && material.shadow_volume == ShadowVolume::None && pass_ != Pass::Title &&
               pass_ != Pass::Opening && pass_ != Pass::Attract;
    }

    // The pass whose 3D is the interface's own, the menus' models, drawn on the screen. Its depth is the interface's, so the scene's holds only the world.
    // Not Overlay: some of its 3D stands in the world, hidden behind it by the scene's depth.
    bool InInterfacePass() const { return recording_to_ == TextureId::None && pass_ == Pass::Menu; }

    static bool UsesDepth(const Material &material) {
        return material.depth_test != DepthTest::Always || material.depth_write || material.shadow_volume != ShadowVolume::None;
    }

    // Classes a draw on the game's thread as it's given, and counts it.
    Classed ClassOf(const Material &material, bool flat, Layer2D layer, bool over_the_window, float min_vertex_alpha) {
        const TextureFacts *texture = material.albedo != TextureId::None ? LiveTexture(material.albedo) : nullptr;
        ClassInput input;
        input.material = &material;
        input.flat = flat;
        input.layer = layer;
        input.over_the_window = over_the_window;
        input.min_vertex_alpha = min_vertex_alpha;
        static const AlphaFacts unseen;
        input.texture = material.albedo == TextureId::None ? nullptr : texture != nullptr ? &texture->alpha : &unseen;
        input.texture_has_alpha = texture == nullptr || texture->has_alpha;
        const Classed classed = Classify(input);
        class_tally_[{pass_, classed.draw_class, RuleText(classed.rule)}]++;
        return classed;
    }

    // The last tick can be drawn until the next one ends, and one being described after that.
    int TicksStillUsing() const { return in_tick_ || !tick_->commands.empty() ? 2 : 1; }

    // Whether what's asked for goes in the tick being described. When paced, that goes for updates and copies between ticks too: done at once, they'd wait for the tick before and then
    // for the GPU to go idle, stalling the game and costing the display a refresh. Kept for the next tick they stay in order, and what the last tick drew keeps its picture.
    bool Describing() const { return in_tick_ || host_.paced; }

    // When paced, updates and copies between ticks go in the next tick, ahead of its drawing, and belong to no pass.
    std::optional<Pass> PassNow() const { return in_tick_ ? std::optional(pass_) : std::nullopt; }

    void RetireTexture(TextureId texture) {
        surface_descs_.erase(texture);
        const auto found = textures_.find(texture);
        mips_stale_.erase(found->second.image);
        Retiring().retired.push_back(found->second);
        textures_.erase(found);
        if (const auto twin = twins_.find(texture); twin != twins_.end()) {
            Retiring().retired.push_back(twin->second.image);
            twins_.erase(twin);
        }
    }

    void RetireMesh(MeshId id) {
        const auto found = meshes_.find(id);
        // Made and gone before a frame began: its fills go with it.
        std::erase_if(fills_, [&](PendingFill &fill) {
            const Mesh &mesh = found->second;
            const bool  its = fill.target == mesh.vertices.buffer || fill.target == mesh.indices.buffer || fill.target == mesh.rest.buffer ||
                             fill.target == mesh.influences.buffer || fill.target == mesh.targets.buffer;
            if (its) {
                gpu_.DestroyBuffer(fill.staging);
            }
            return its;
        });
        Retiring().retired_buffers.push_back(found->second.vertices);
        Retiring().retired_buffers.push_back(found->second.indices);
        for (const Buffer *kept : {&found->second.previous, &found->second.rest, &found->second.influences, &found->second.targets}) {
            if (kept->buffer != VK_NULL_HANDLE) {
                Retiring().retired_buffers.push_back(*kept);
            }
        }
        meshes_.erase(found);
    }

    // What no later tick can use goes with this one, to be retired once it's played.
    void CountDownDoomed() {
        for (auto doomed = doomed_textures_.begin(); doomed != doomed_textures_.end();) {
            if (--doomed->second > 0) {
                ++doomed;
                continue;
            }
            tick_->retire_textures.push_back(doomed->first);
            doomed = doomed_textures_.erase(doomed);
        }
        for (auto doomed = doomed_meshes_.begin(); doomed != doomed_meshes_.end();) {
            if (--doomed->second > 0) {
                ++doomed;
                continue;
            }
            tick_->retire_meshes.push_back(doomed->first);
            doomed = doomed_meshes_.erase(doomed);
        }
    }

    // Plays a tick for the first time, making it the last tick, and gives back the one no longer needed.
    Tick *Advance(Tick *tick) {
        FinishLinking();
        if (tick->reshape) {
            Reshape(*tick->reshape);
        }
        if (tick->forget_places) {
            tracker_.Cut();
        }
        tick->serial = ++serial_;
        // Frames will need this next, and a tick's first playing doesn't, so a worker can do it alongside. Unpaced with motion, the first playing is the frame
        // shown, and needs it.
        const bool link_now = host_.paced && interpolate_.load() && !tick->cut;
        linked_ = false;
        rewrites_known_ = false;
        if (MotionWanted() && !host_.paced && !tick->cut) {
            const double started = Now();
            link_ = tracker_.Link(*newest_, *tick);
            link_seconds_ += Now() - started;
            linked_ = true;
        } else if (link_now) {
            linked_ = true;
            linking_ = true;
            workers_.Start([this, before = newest_, now = tick] {
                const double started = Now();
                link_ = tracker_.Link(*before, *now);
                link_seconds_ += Now() - started;
            });
        }
        // What a lean tick skipped is wanted where this tick reads it, or won't copy the screen into the same place again. Its last frame shown
        // made it: its copies of the screen and the surfaces drawn from them are taken from that frame's stand-ins, and its picture that frame
        // kept (EndFrame). What none made, the tick's screen is played for now, as it is where its depth was asked and not yet answered: so what
        // a lean tick skipped is only ever the newest tick's, and made when wanted.
        promotions_.clear();
        if (newest_lean_ && newest_ != nullptr) {
            const std::vector<TextureId> next = ScreenCopies(*tick);
            bool                         unmade = depth_owed_ == newest_->serial;
            for (const TextureId texture : skipped_) {
                const TextureId one[] = {texture};
                if ((texture == last_frame_ || std::ranges::binary_search(next, texture)) && !SamplesAny(*tick, one)) {
                    continue; // not wanted: made again (the picture by every first playing that isn't lean)
                }
                // A plain texture's stand-in is a surface, which may hold linear light the texture's encoding can't: those the screen played makes.
                const auto twin = twins_.find(texture);
                if (texture == last_frame_ ? shown_kept_picture_
                                           : twin != twins_.end() && twin->second.made_in == newest_->serial && textures_.at(texture).surface) {
                    if (texture != last_frame_) {
                        promotions_.push_back(texture);
                    }
                } else {
                    unmade = true;
                }
            }
            if (unmade) {
                promotions_.clear(); // the screen played whole makes them all
                PlayLeanTicksScreen();
            }
        }
        newest_lean_ = false;
        skipped_.clear();
        depth_owed_ = 0;
        shown_kept_picture_ = false;
        std::vector<TextureId> skips;
        lean_ = PlaysLean(*tick, &taints_, &skips);
        const TextureId last[] = {last_frame_};
        lean_reads_last_ = lean_ && SamplesAny(*tick, last);
        Play(*tick, nullptr, !host_.paced);
        newest_lean_ = std::exchange(lean_, false);
        newest_reads_last_ = std::exchange(lean_reads_last_, false);
        if (newest_lean_) {
            skipped_ = std::move(skips);
            if (std::ranges::any_of(tick->commands, [](const Tick::Command &command) { return std::holds_alternative<Tick::ReadDepth>(command); })) {
                depth_owed_ = tick->serial;
            }
        }
        for (const TextureId texture : tick->retire_textures) {
            RetireTexture(texture);
        }
        for (const MeshId mesh : tick->retire_meshes) {
            RetireMesh(mesh);
        }
        Tick *freed = before_;
        before_ = newest_;
        newest_ = tick;
        return freed;
    }

    // The textures a tick copies the screen into.
    static std::vector<TextureId> ScreenCopies(const Tick &tick) {
        std::vector<TextureId> copies;
        for (const Tick::Command &command : tick.commands) {
            if (const auto *grab = std::get_if<Tick::GrabScreen>(&command)) {
                copies.push_back(grab->surface);
            } else if (const auto *blit = std::get_if<Tick::Blit>(&command); blit != nullptr && blit->from == TextureId::None && blit->to != TextureId::None) {
                copies.push_back(blit->to);
            }
        }
        std::ranges::sort(copies);
        return copies;
    }

    // Whether anything in a tick samples one of these textures: a mesh, a 2D draw, a blit from it.
    static bool SamplesAny(const Tick &tick, std::span<const TextureId> textures) {
        const auto among = [&](TextureId texture) { return texture != TextureId::None && std::ranges::find(textures, texture) != textures.end(); };
        for (const Tick::MeshRecord &record : tick.meshes) {
            if (among(record.draw.material.albedo) || among(record.draw.water_pattern)) {
                return true;
            }
        }
        for (const Tick::FlatRecord &record : tick.flats) {
            if (among(record.material.albedo)) {
                return true;
            }
        }
        for (const Tick::Command &command : tick.commands) {
            if (const auto *blit = std::get_if<Tick::Blit>(&command); blit != nullptr && among(blit->from)) {
                return true;
            }
        }
        return false;
    }

    // Whether a tick's first playing can leave the screen alone (VulkanHost::lean_ticks): paced, where it's never shown. What it leaves, the frames
    // shown make: they draw the screen, answer its depth reads (a frame later than the tick's own first playing would) and copy the screen as the
    // tick does, and the last of them stands for the tick where the next reads what it made (Advance). What's drawn into a surface from the screen
    // (from its copies or the last picture, or from a surface so drawn) is the screen's too: the lean playing leaves all that surface's work in
    // the tick, and the frames shown make it. Marked in *taints, by command; *skips takes what the lean playing doesn't make. Not lean where the
    // tick copies the scene's depth, draws into a surface sharing it, or draws water from the last picture.
    bool PlaysLean(const Tick &tick, std::vector<std::uint8_t> *taints, std::vector<TextureId> *skips) const {
        taints->clear();
        skips->clear();
        if (!host_.paced || !host_.lean_ticks) {
            return false;
        }
        TextureId target = TextureId::None;
        for (std::size_t index = 0; index < tick.commands.size(); index++) {
            const Tick::Command &command = tick.commands[index];
            if (std::holds_alternative<Tick::CopySceneDepth>(command)) {
                return false;
            }
            if (const auto *to = std::get_if<Tick::DrawTo>(&command)) {
                target = to->target;
                // A surface drawn against the scene's depth, which a lean playing leaves undrawn.
                if (const auto found = textures_.find(target);
                    found != textures_.end() && found->second.surface && found->second.depth == VK_NULL_HANDLE && !found->second.depth_deferred) {
                    return false;
                }
            }
            // Water that can't be drawn from the screen (into a surface, or in the interface after the split) is drawn from the last tick's picture.
            if (const auto *mesh = std::get_if<Tick::Mesh>(&command)) {
                const Tick::MeshRecord &record = tick.meshes[mesh->index];
                if (record.draw.refracts && (target != TextureId::None || record.interface_target || tick.passes[index] == Pass::Menu)) {
                    return false;
                }
            }
        }
        *skips = ScreenCopies(tick);
        skips->push_back(last_frame_);
        const auto skipped = [&](TextureId texture) { return texture != TextureId::None && std::ranges::find(*skips, texture) != skips->end(); };
        // Until nothing more is found: a surface drawn from one found later in the tick reads it as the last tick left it, but is the screen's all the same.
        for (bool found = true; found;) {
            found = false;
            const auto taint = [&](TextureId surface) {
                if (!skipped(surface)) {
                    skips->push_back(surface);
                    found = true;
                }
            };
            target = TextureId::None;
            for (const Tick::Command &command : tick.commands) {
                if (const auto *to = std::get_if<Tick::DrawTo>(&command)) {
                    target = to->target;
                } else if (const auto *blit = std::get_if<Tick::Blit>(&command)) {
                    if (blit->to != TextureId::None && skipped(blit->from)) {
                        taint(blit->to);
                    }
                } else if (target == TextureId::None) {
                } else if (const auto *mesh = std::get_if<Tick::Mesh>(&command)) {
                    const Tick::MeshRecord &record = tick.meshes[mesh->index];
                    if (skipped(record.draw.material.albedo) || skipped(record.draw.water_pattern)) {
                        taint(target);
                    }
                } else if (const auto *flat = std::get_if<Tick::Flat>(&command); flat != nullptr && skipped(tick.flats[flat->index].material.albedo)) {
                    taint(target);
                }
            }
        }
        // Each command aimed at a surface so found, and each copy into one.
        taints->assign(tick.commands.size(), 0);
        target = TextureId::None;
        for (std::size_t index = 0; index < tick.commands.size(); index++) {
            const Tick::Command &command = tick.commands[index];
            if (const auto *to = std::get_if<Tick::DrawTo>(&command)) {
                target = to->target;
            } else if (const auto *blit = std::get_if<Tick::Blit>(&command)) {
                (*taints)[index] = blit->from != TextureId::None && blit->to != TextureId::None && skipped(blit->to) ? 1 : 0;
            } else if (!std::holds_alternative<Tick::UpdateMesh>(command) && !std::holds_alternative<Tick::UpdateTexture>(command) &&
                       !std::holds_alternative<Tick::GrabScreen>(command) && !std::holds_alternative<Tick::ReadDepth>(command)) {
                (*taints)[index] = target != TextureId::None && skipped(target) ? 1 : 0;
            }
        }
        std::ranges::sort(*skips);
        return true;
    }

    // The screen of the newest tick, played lean, played now (only the screen: its updates and surfaces are done), so its picture and its copies of the
    // screen are made.
    void PlayLeanTicksScreen() {
        screen_only_ = true;
        Play(*newest_, nullptr, false);
        screen_only_ = false;
        if (depth_owed_ == newest_->serial) {
            depth_owed_ = 0; // answered by it
        }
        newest_lean_ = false;
        skipped_.clear();
    }

    // In a lean first playing, whether a command runs: what lasts past the frame (updates, and what's drawn into a surface, but not from the screen),
    // and nothing on the screen. Playing only the screen of a tick played lean, the rest.
    bool RunsLean(const Tick::Command &command, std::size_t index) const {
        if (std::holds_alternative<Tick::DrawTo>(command)) {
            return true;
        }
        if (index < taints_.size() && taints_[index] != 0) {
            return screen_only_;
        }
        if (std::holds_alternative<Tick::UpdateMesh>(command) || std::holds_alternative<Tick::UpdateTexture>(command)) {
            return lean_;
        }
        if (std::holds_alternative<Tick::GrabScreen>(command) || std::holds_alternative<Tick::ReadDepth>(command)) {
            return screen_only_;
        }
        if (const auto *blit = std::get_if<Tick::Blit>(&command)) {
            return (blit->from != TextureId::None && blit->to != TextureId::None) == lean_;
        }
        return (drawing_to_ != TextureId::None) == lean_;
    }

    // Everything sized from the window, made again. What's in the surfaces comes across, for a surface written once and only read since.
    void Reshape(const Tick::Reshape &shape) {
        CloseOpenFrame(); // what it draws with is made again
        Check(vkDeviceWaitIdle(gpu_.Device()), "vkDeviceWaitIdle");
        if (reflection_ != TextureId::None) { // made again at the new size when next wanted
            gpu_.DestroyImage(textures_.at(reflection_));
            textures_.erase(reflection_);
            reflection_ = TextureId::None;
        }
        target_width_ = shape.width;
        target_height_ = shape.height;
        out_width_ = shape.window_width;
        out_height_ = shape.window_height;
        fit_ = shape.fit;
        for (auto &[id, twin] : twins_) {
            gpu_.DestroyImage(twin.image);
        }
        twins_.clear();
        gpu_.DestroyImage(older_frame_);
        gpu_.DestroyImage(target_);
        gpu_.DestroyImage(interface_);
        gpu_.DestroyImage(shown_);
        if (window_.image != VK_NULL_HANDLE) {
            gpu_.DestroyImage(window_);
            window_ = {};
        }
        DestroyMotion();
        DestroyDepth();
        CreateTarget();
        std::vector<Image> old;
        for (auto &[id, desc] : surface_descs_) {
            Image &image = textures_.at(id);
            Image  made = MakeSurface(SurfacePlacement(frame_, desc, target_width_, target_height_, fit_), desc.has_alpha, !desc.shares_scene_depth, image.depth_deferred);
            old.push_back(image);
            image = made;
        }
        gpu_.OneShot([&](VkCommandBuffer commands) {
            std::size_t next = 0;
            for (auto &[id, desc] : surface_descs_) {
                const Image &from = old[next++];
                const Image &to = textures_.at(id);
                // Made since the last frame began, it holds nothing yet, and the next frame clears what replaces it.
                if (std::ranges::contains(uncleared_textures_, id)) {
                    continue;
                }
                // Frame to frame: where the frame lies in an image that follows the window depends on the window, and what's past it may not have anywhere to go.
                const Rect all = {0.0f, 0.0f, static_cast<float>(from.logical_width), static_cast<float>(from.logical_height)};
                RecordBlit(commands, from, PlaceRect(from, all), to, PlaceRect(to, all), VK_FILTER_LINEAR);
            }
        });
        for (Image &image : old) {
            gpu_.DestroyImage(image);
        }
        older_frame_ = MakeSurface(textures_.at(last_frame_), true, false);
        if (gpu_.HasWindow()) {
            gpu_.CreateSwapchain();
            NoteNewSwapchain();
        }
    }

    void DestroyDepth() {
        vkDestroyImageView(gpu_.Device(), depth_read_view_, nullptr);
        depth_read_view_ = VK_NULL_HANDLE;
        gpu_.DestroyDepth(&depth_image_, &depth_allocation_, &depth_view_);
        gpu_.DestroyDepth(&interface_depth_image_, &interface_depth_allocation_, &interface_depth_view_);
        if (window_depth_image_ != VK_NULL_HANDLE) {
            gpu_.DestroyDepth(&window_depth_image_, &window_depth_allocation_, &window_depth_view_);
        }
    }

    void FinishLinking() {
        if (linking_) {
            linking_ = false;
            try {
                workers_.Finish();
            } catch (...) {
                linked_ = false; // what's there is the last tick's
                throw;
            }
        }
    }

    // False if the window had no image to draw on.
    bool DrawMoment(float moment, bool show) {
        if (!has_picture_) {
            return false;
        }
        if (!rewrites_known_) {
            rewrites_ = FindRewrites(*newest_);
            rewrites_known_ = true;
        }
        const Moment between = {std::max(moment, 0.0f), moment < 1.0f && !newest_->cut};
        // Only then: linking a tick after a cut would bring back what the cut forgot.
        FinishLinking();
        if ((between.moving || MotionWanted()) && !linked_ && !newest_->cut) {
            link_ = tracker_.Link(*before_, *newest_);
            linked_ = true;
        }
        return Play(*newest_, &between, show);
    }

    // Waits for the render thread to take what it's been handed, telling it not to hold it for its moment.
    void WaitForRenderThread(std::unique_lock<std::mutex> &hand) {
        game_waiting_ = true;
        hand_changed_.notify_all();
        hand_changed_.wait(hand, [&] { return pending_ == nullptr || stop_; });
        game_waiting_ = false;
        if (failure_) {
            std::rethrow_exception(failure_);
        }
    }

    // What's done between ticks comes after the tick before it, so that tick has to have been played.
    void Settle() {
        if (host_.paced) {
            std::unique_lock hand(hand_lock_);
            WaitForRenderThread(hand);
        }
    }

    void RenderThread() {
        t_render_thread = true;
        try {
            while (PacedFrame()) {
            }
        } catch (...) {
            const std::scoped_lock hand(hand_lock_);
            failure_ = std::current_exception();
            stop_ = true;
        }
        hand_changed_.notify_all();
    }

    // Plays each tick that the frame needs, or only one the game is waiting on.
    void PlayWanted(double show, double lead, bool only_if_waiting = false) {
        while (true) {
            Tick *tick = nullptr;
            {
                const std::scoped_lock hand(hand_lock_);
                if (pending_ == nullptr || (!game_waiting_ && (only_if_waiting || !tick_clock_.WantsNextTick(show, lead)))) {
                    return;
                }
                tick = pending_;
            }
            Tick  *freed = nullptr;
            double spent = 0.0;
            {
                const std::scoped_lock drawing(drawing_lock_);
                const std::scoped_lock gpu(gpu_lock_);
                const double           started = Now();
                freed = Advance(tick);
                spent = Now() - started;
                lock_free_ = 0.0;
            }
            {
                const std::scoped_lock hand(hand_lock_);
                tick_work_ += spent;
                pending_ = nullptr;
                spare_ = freed;
                tick_clock_.NotePlayed();
                pace_.ticks++;
            }
            hand_changed_.notify_all();
        }
    }

    // What frames did under the old way says nothing about the new one, and judged by it they'd all look late. A refresh that's been measured still stands if only the limit changed.
    void StartPacingAgain(bool keep_refresh = false) {
        const std::scoped_lock hand(hand_lock_);
        if (keep_refresh) {
            display_.StopHolding();
        } else {
            display_.ForgetTiming();
            measuring_since_ = 0.0;
            spaced_by_clock_ = false;
        }
        missed_at_check_ = display_.Missed();
        frames_ahead_ = 1;
        clean_checks_ = 0;
        backed_off_ = false;
        // A first frame reported late would have it learn too short a refresh, until enough have come to put that right: a whole check's worth.
        skip_check_ = true;
        frames_since_check_ = 0;
    }

    void FollowWindowSettings() {
        const HdrBrightness brightness = HeldBrightness(paper_white_.load(), peak_brightness_.load());
        if (brightness != gpu_.WantedHdrBrightness()) {
            const std::scoped_lock gpu(gpu_lock_);
            gpu_.SetHdrBrightness(brightness);
        }
        const PresentMode   mode = present_mode_.load();
        const DisplayOutput output = display_output_.load();
        if (mode == gpu_.WantedPresentMode() && output == gpu_.WantedDisplayOutput()) {
            return;
        }
        {
            const std::scoped_lock gpu(gpu_lock_);
            if (mode != gpu_.WantedPresentMode()) {
                gpu_.SetPresentMode(mode);
            }
            if (output != gpu_.WantedDisplayOutput()) {
                gpu_.SetDisplayOutput(output);
                PrepareOutputs();
            }
            NoteNewSwapchain();
        }
        StartPacingAgain();
    }

    std::uint64_t Missed() const { return display_.Missed() + schedule_seen_.missed; }

    double TargetFromClock(std::uint64_t time) const { return static_cast<double>(time) * 1e-9 + present_clock_offset_; }

    // The two clocks are read together only roughly, so a reading that took a while is left out, and the rest only nudge what's known: how far apart they are moves slowly, if at all.
    void FollowPresentClock() {
        const double now = Now();
        if (now < next_clock_reading_) {
            return;
        }
        const std::uint64_t time = gpu_.PresentClock();
        const double        after = Now();
        if (time == 0 || after - now > kSlowestClockReading) {
            return;
        }
        next_clock_reading_ = after + kClockReadingEvery;
        const double offset = (now + after) * 0.5 - static_cast<double>(time) * 1e-9;
        present_clock_offset_ += present_clock_known_ ? (offset - present_clock_offset_) * kClockFollow : offset - present_clock_offset_;
        present_clock_known_ = true;
    }

    // A frame seen a refresh or more late, meant to be seen at this time. What held it up is told once its GPU time is known, a frame or two later.
    void NoteLate(std::uint64_t id, double meant) { late_waiting_[late_waiting_count_++ % late_waiting_.size()] = {.id = id, .meant = meant}; }

    // Every frame sent to the GPU, shown or not, in the order sent, and the late frames waiting for them. Where the GPU's clock is read beside the
    // host's, a frame's work ended when its last timestamp says. Otherwise it can't begin before it's sent, nor before the one before it is done; that it
    // began then and took as long as it was timed is when it ended, near enough (a little after, if anything: blaming the GPU over what's after it).
    // Untimed, it's taken to end as it begins.
    void FollowGpuEnds() {
        {
            const std::scoped_lock times_hand(gpu_times_lock_);
            gpu_followed_ = std::max(gpu_followed_, gpu_newest_ - std::min<std::uint64_t>(gpu_newest_, gpu_took_.size()));
            while (gpu_followed_ < gpu_newest_) {
                const std::uint64_t serial = ++gpu_followed_;
                const GpuTook      &took = gpu_took_[serial % gpu_took_.size()];
                if (took.serial != serial) {
                    continue; // frames are collected in the order they're sent: one not there by now never will be
                }
                gpu_free_ = took.ended > 0.0 ? took.ended : std::max(took.submitted, gpu_free_) + std::max(took.seconds, 0.0);
                if (took.present != 0) {
                    shown_ends_[took.present % shown_ends_.size()] = {.id = took.present,
                                                                       .handed = took.handed,
                                                                       .acquire_wait = took.acquire_wait,
                                                                       .fence_wait = took.fence_wait,
                                                                       .gpu_end = gpu_free_};
                    shown_followed_ = std::max(shown_followed_, took.present);
                }
            }
        }
        const std::size_t waiting = std::min(late_waiting_count_, late_waiting_.size()); // more than it holds lose the oldest: a count, not a record
        std::size_t       kept = 0;
        for (std::size_t i = 0; i < waiting; i++) {
            const LateFrame late = late_waiting_[i];
            if (late.id > shown_followed_) {
                late_waiting_[kept++] = late;
                continue;
            }
            const ShownEnd &frame = shown_ends_[late.id % shown_ends_.size()];
            if (frame.id != late.id) {
                continue; // gone round, or never collected: not known after all
            }
            // Handed over late, less its waits for the GPU and the window: the game's or the render thread's doing. Late only for the waits, theirs. The
            // display needs some time after both, so what ends just before its refresh is late too, by whichever ended last.
            const double meant = late.meant - kLateWithin;
            if (frame.handed - frame.acquire_wait - frame.fence_wait > meant) {
                late_sent_++;
            } else if (frame.handed - frame.acquire_wait > meant) {
                late_done_++;
            } else if (frame.handed > meant) {
                late_window_++;
            } else if (frame.gpu_end > meant) {
                late_done_++;
            } else {
                NoteInTime(late.meant - std::max(frame.handed, frame.gpu_end));
            }
        }
        late_waiting_count_ = kept;
    }

    void NoteInTime(double spare) {
        late_in_time_++;
        least_spare_ = late_in_time_ == 1 ? spare : std::min(least_spare_, spare);
    }

    // What's been heard from the display. False if it turns out frames can't be timed on it.
    bool FollowDisplay() {
        const std::scoped_lock gpu(gpu_lock_);
        FollowPresentClock();
        bool       clock_lost = false;
        const bool same = gpu_.TakeShown(&shown_frames_, &clock_lost);
        reports_awaited_ -= std::min<std::size_t>(reports_awaited_, shown_frames_.size());
        if (clock_lost) {
            return false;
        }
        if (!same) {
            schedule_.SetRefresh(0.0); // moved to another display, perhaps
            first_timed_frame_ = Now(); // which gets as long to say so as any
        }
        if (schedule_.Refresh() == 0.0) {
            const std::optional<double> refresh = gpu_.FixedRefresh();
            if (!refresh) {
                return false;
            }
            schedule_.SetRefresh(*refresh);
            schedule_.SetImages(gpu_.Images().size());
        }
        const std::scoped_lock hand(hand_lock_);
        for (const ShownFrame &frame : shown_frames_) {
            if (frame.shown == 0 || !present_clock_known_ || schedule_.Refresh() == 0.0) {
                continue;
            }
            const double        shown = TargetFromClock(frame.shown);
            const double        target = frame.target != 0 ? TargetFromClock(frame.target) : 0.0;
            const double        ready = frame.ready != 0 ? TargetFromClock(frame.ready) : 0.0;
            const std::uint64_t missed_before = schedule_.Missed();
            schedule_.NoteShown(target, shown, ready);
            if (schedule_.Missed() != missed_before && target > 0.0 && ready > 0.0) {
                // The driver says when its GPU work was done.
                if (ready > target) {
                    late_done_++;
                } else {
                    NoteInTime(target - ready);
                }
            }
            if (last_shown_ > 0.0) {
                if (intervals_.size() == kIntervalsKept) {
                    intervals_.erase(intervals_.begin(), intervals_.begin() + static_cast<std::ptrdiff_t>(kIntervalsKept / 2));
                }
                intervals_.push_back(static_cast<float>((shown - last_shown_) * 1000.0));
            }
            last_shown_ = shown;
        }
        shown_frames_.clear();
        schedule_seen_ = {.ready = schedule_.Ready(), .lead = schedule_.Lead(), .missed = schedule_.Missed()};
        return true;
    }

    // Each frame is sent with the time it should be seen and begun no earlier than it has to be, so that no frame waits to be shown, and how long one takes can't move when it's seen.
    bool HoldForTarget(double limit) {
        new_picture_ = true;
        keep_shown_ = false;
        limit_followed_ = limit;
        const bool works = FollowDisplay();
        // Going by the frames sent: a slow first tick, or a change of display mode, says nothing about the display.
        if (!works || (!schedule_.Ready() && first_timed_frame_ > 0.0 && Now() - first_timed_frame_ > kLongestTimingWait)) {
            StopTimingFrames(!works);
            return HoldToFrameLimit();
        }
        const double spacing = limit > 0.0 ? 1.0 / limit : 0.0;
        if (schedule_.Ready()) {
            aimed_at_ = schedule_.Next(Now(), spacing);
            next_frame_due_ = aimed_at_ - schedule_.Lead();
        } else {
            // The display says nothing until it's been shown a frame or two.
            next_frame_due_ = std::max(next_frame_due_ + std::max(spacing, kFastestUntimedFrame), Now() - spacing);
        }
        return WaitForFrameDue();
    }

    void StopTimingFrames(bool for_good) {
        {
            const std::scoped_lock gpu(gpu_lock_);
            gpu_.StopTimingPresents(for_good);
            NoteNewSwapchain();
        }
        StartPacingAgain();
    }

    // On a display with a grid, every refresh gets a frame and only some of them are new, once they've run free for long enough to measure one: see DisplayClock::NewPicture. Otherwise, or if
    // that can't be measured, frames are spaced from when the last was due, and one running late doesn't earn the next ones an early start. False once it's time to stop.
    bool HoldToFrameLimit() {
        const double limit = frame_limit_.load();
        aimed_at_ = 0.0;
        if (gpu_.TimesPresents()) {
            return HoldForTarget(limit);
        }
        // Frames spaced evenly by the clock look like a grid, and would have it decide there was no need for a limit. A variable display running flat out looks like one too, until it's found.
        spaced_by_clock_ = limit > 0.0 && (spaced_by_clock_ || display_.Variable());
        const bool on_grid = gpu_.CanWaitForPresent() && gpu_.HoldsFrames() && !spaced_by_clock_;
        new_picture_ = true;
        keep_shown_ = limit > 0.0 && on_grid;
        if (limit != limit_followed_) {
            limit_followed_ = limit;
            StartPacingAgain(on_grid || spaced_by_clock_);
        }
        if (limit <= 0.0) {
            next_frame_due_ = 0.0;
            return true;
        }
        const double spacing = 1.0 / limit;
        if (measuring_since_ == 0.0) {
            measuring_since_ = Now();
        }
        if (on_grid && display_.Measured()) {
            new_picture_ = display_.NewPicture(spacing);
            return true;
        }
        if (on_grid && Now() - measuring_since_ < kLongestMeasuring) {
            return true;
        }
        {
            const std::scoped_lock hand(hand_lock_);
            display_.StopHolding();
            next_frame_due_ = std::max(next_frame_due_ + spacing, Now() - spacing);
        }
        return WaitForFrameDue();
    }

    bool WaitForFrameDue() {
        while (true) {
            const double left = next_frame_due_ - Now();
            if (left <= 0.0) {
                return true;
            }
            PlayWanted(0.0, 0.0, true);
            std::unique_lock hand(hand_lock_);
            // Only a limit that's holding frames back explains refreshes going by. One above what the display does holds nothing, and they count as ever.
            skip_check_ = true;
            frames_ahead_ = 1; // frames have longer than a refresh to be ready
            // Playing that tick took some of the time.
            hand_changed_.wait_for(hand, std::chrono::duration<double>(std::max(0.0, next_frame_due_ - Now())), [&] { return stop_ || (game_waiting_ && pending_ != nullptr); });
            if (stop_) {
                return false;
            }
        }
    }

    bool PacedFrame() {
        {
            std::unique_lock hand(hand_lock_);
            hand_changed_.wait(hand, [&] { return stop_ || pending_ != nullptr || pace_.ticks > 0; });
            if (stop_) {
                return false;
            }
        }
        FollowWindowSettings();
        if (!HoldToFrameLimit()) {
            return false;
        }
        const double started = Now();
        const bool   targeted = aimed_at_ > 0.0;
        const double lead = targeted ? schedule_.Lead() : display_.Interval() * frames_ahead_;
        const double show = targeted ? aimed_at_ : display_.NextShow(started, draw_time_, frames_ahead_);
        PlayWanted(show, lead);
        const bool new_picture = new_picture_ || !has_shown_;
        float      moment = 1.0f;
        {
            const std::scoped_lock hand(hand_lock_);
            if (pace_.ticks == 0) {
                if (targeted) {
                    schedule_.TakeBack();
                }
                return true;
            }
            if (new_picture) {
                const TickMoment at = tick_clock_.MomentAt(show, lead);
                moment = interpolate_.load() ? at.moment : 1.0f;
            }
        }
        std::uint64_t id = 0;
        bool          drawn = false;
        double        spent = 0.0;
        double        linking = 0.0;
        double        waited = 0.0;
        {
            const std::scoped_lock drawing(drawing_lock_);
            const std::scoped_lock gpu(gpu_lock_);
            const double           before = Now();
            drawn = new_picture ? DrawMoment(moment, true) : ShowAgain();
            spent = Now() - before;
            waited = std::exchange(lock_free_, 0.0);
            id = present_id_;
            linking = link_seconds_;
            link_seconds_ = 0.0;
        }
        {
            const std::scoped_lock hand(hand_lock_);
            frame_work_ += drawn && new_picture ? spent : 0.0;
            frame_wait_ += drawn && new_picture ? waited : 0.0;
            link_work_ += linking;
            pace_.frames += drawn && new_picture ? 1 : 0;
        }
        if (drawn) {
            frames_shown_.fetch_add(new_picture ? 1 : 0);
        } else {
            if (targeted) {
                schedule_.TakeBack();
            }
            PlayWanted(show, lead, true);
            // Nothing to show on, as when minimised: ticks still have to be played, but there's no hurry to look again.
            std::this_thread::sleep_for(kNothingToShowOn);
            return true;
        }
        if (gpu_.TimesPresents()) {
            return true; // its report comes when it comes
        }
        display_.NoteDrawn(show, id);
        if (new_picture) {
            draw_time_ += (Now() - started - draw_time_) * 0.05;
        }
        std::uint64_t awaited = id;
        const bool    holds_frames = gpu_.HoldsFrames();
        if (gpu_.CanWaitForPresent() && holds_frames) {
            // Waiting for the frame before leaves this one queued behind it, so it has longer than a refresh to be ready.
            awaited = id - static_cast<std::uint64_t>(frames_ahead_ - 1);
            // Moving to a frame ahead asks after one already reported.
            if (awaited <= reported_id_ || awaited <= presented_before_swapchain_ || !WaitUntilShown(awaited, show, lead)) {
                const std::scoped_lock hand(hand_lock_);
                last_shown_ = new_picture ? 0.0 : last_shown_; // when this one was seen isn't known, so the next can't say how long it took
                last_seen_ = 0.0;
                display_.NoteUnseen();
                return true;
            }
            reported_id_ = awaited;
        } else {
            // A driver with no display timing normally holds us back at the swapchain. If it doesn't, this keeps the thread from running flat out.
            std::this_thread::sleep_until(std::chrono::steady_clock::now() + std::chrono::duration<double>(std::max(0.0, kFastestFrame - (Now() - started))));
        }
        const double shown = Now();
        const std::scoped_lock hand(hand_lock_);
        if (new_picture) { // what's seen is how long each new picture stays up
            if (last_shown_ > 0.0) {
                if (intervals_.size() == kIntervalsKept) {
                    intervals_.erase(intervals_.begin(), intervals_.begin() + static_cast<std::ptrdiff_t>(kIntervalsKept / 2));
                }
                intervals_.push_back(static_cast<float>((shown - last_shown_) * 1000.0));
            }
            last_shown_ = shown;
        }
        const double        interval = display_.Interval();
        const std::uint64_t missed_before = display_.Missed();
        display_.NoteShown(shown, awaited);
        if (gpu_.CanWaitForPresent() && holds_frames) {
            // It was meant for the refresh after the frame before was seen, where that's the one waited for last.
            if (display_.Missed() != missed_before && last_seen_ > 0.0 && last_seen_id_ + 1 == awaited && interval > 0.0) {
                NoteLate(awaited, last_seen_ + interval);
            }
            last_seen_ = shown;
            last_seen_id_ = awaited;
            FollowGpuEnds();
        }
        // Missing refreshes costs more than a refresh of latency, so a frame queues ahead once they're being missed, and stops once they've long stopped.
        frames_since_check_++;
        if (frames_since_check_ >= kFramesPerCheck && (!gpu_.CanWaitForPresent() || !holds_frames || skip_check_)) {
            frames_since_check_ = 0;
            skip_check_ = false;
            missed_at_check_ = display_.Missed();
        } else if (frames_since_check_ >= kFramesPerCheck) {
            frames_since_check_ = 0;
            if (display_.Missed() - missed_at_check_ > kFramesPerCheck / 16) {
                if (backed_off_ && clean_checks_ < clean_checks_needed_) {
                    clean_checks_needed_ *= 2; // it had only just stopped
                }
                backed_off_ = false;
                frames_ahead_ = kMostFramesAhead;
                clean_checks_ = 0;
            } else if (++clean_checks_ >= clean_checks_needed_ && frames_ahead_ > 1) {
                frames_ahead_ = 1;
                backed_off_ = true;
                clean_checks_ = 0;
            }
            missed_at_check_ = display_.Missed();
        }
        return true;
    }

    // False if it hasn't arrived after a long while, as with a window nobody can see, or there's nothing to learn from when it did.
    bool WaitUntilShown(std::uint64_t id, double show, double lead) {
        const double gave_up = Now() + kLongestDisplayWait;
        VkResult     result = gpu_.WaitForPresent(id, kDisplayWait);
        while (result == VK_TIMEOUT) {
            // The display doesn't get to hold up a tick. Playing a long one means the time this returns says nothing about when the frame was seen; giving up after every short one could
            // lose every frame, when ticks and frames keep the same time.
            const double before_playing = Now();
            PlayWanted(show, lead, true);
            const double playing = Now() - before_playing;
            {
                const std::scoped_lock hand(hand_lock_);
                if (stop_ || Now() > gave_up || playing > kPlayingTooLong) {
                    return false;
                }
            }
            result = gpu_.WaitForPresent(id, kDisplayWait);
        }
        return result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR; // anything else, the next frame finds out about the swapchain
    }

    static bool Blended(const Classed &classed) { return classed.draw_class == DrawClass::Transparent || classed.draw_class == DrawClass::Effect; }

    // Object to eye, as the camera stands for this draw: what the mesh shader takes it through before projecting.
    Mat4 EyeFrom(const MeshDraw &draw) const { return Multiply(Multiply(Multiply(camera_.view, draw.projection), draw.transform), draw.local); }

    void AddMesh(Tick::MeshRecord &&record) {
        const Material &material = record.draw.material;
        record.interface_target = InInterfacePass() && Pipelines::InterfaceHolds(material.blend) && material.shadow_volume == ShadowVolume::None;
        record.interface_depth = InInterfacePass() && !record.interface_target && UsesDepth(material);
        record.draw.material.albedo = Sampled(record.draw.material.albedo);
        record.view = tick_->ViewIndex(camera_.view);
        record.projection = camera_.projection;
        NoteScene(record);
        tick_->meshes.push_back(std::move(record));
        tick_->Record(Tick::Mesh{static_cast<std::uint32_t>(tick_->meshes.size() - 1)}, PassNow());
    }

    // Sprites drawn after this mesh stand in its scene.
    void NoteScene(const Tick::MeshRecord &record) {
        if (scene_ < 0 || tick_->scenes[static_cast<std::size_t>(scene_)].view != record.view || tick_->scenes[static_cast<std::size_t>(scene_)].projection != record.projection) {
            tick_->scenes.push_back({record.view, record.projection});
            scene_ = static_cast<std::int32_t>(tick_->scenes.size() - 1);
        }
        target_scenes_[recording_to_] = scene_;
    }

    // Draws a tick as one frame: for the first time, or for a moment between ticks.
    bool Play(const Tick &tick, const Moment *moment, bool show) {
        moment_ = moment;
        playing_serial_ = tick.serial;
        playing_tick_ = &tick;
        fires_waiting_.clear();
        struct Played {
            const Tick *&tick;
            ~Played() { tick = nullptr; } // the game may have it back
        } played{playing_tick_};
        glows_drawn_ = false;
        refraction_copy_fresh_ = false;
        showing_ = show && gpu_.HasWindow();
        restoring_bytes_ = RestoringBytes(tick);
        const bool motion = MotionWanted();
        if (motion != motion_) {
            motion_ = motion;
            history_[0].serial = history_[1].serial = 0; // nothing drawn without motion can be followed
        }
        if (motion_) {
            EnsureMotionImages();
        }
        const AntiAliasing anti_aliasing = anti_aliasing_.load();
        // FSR wants the scene's depth, and where it can't run is drawn as TAA.
        fsr_on_ = motion_ && anti_aliasing == AntiAliasing::Fsr && depth_read_view_ != VK_NULL_HANDLE && fsr_.RunsAt(target_width_, target_height_);
        taa_ = motion_ && (anti_aliasing == AntiAliasing::Taa || (anti_aliasing == AntiAliasing::Fsr && !fsr_on_));
        // Under TAA, the world's textures half a step of the render scale sharper: at half the window's size, half a mip. FSR a mip sharper again,
        // as AMD asks: it keeps the finer texels steady.
        taa_mip_bias_ = (taa_ || fsr_on_) && scaled_ && out_width_ > 0 ? 0.5f * std::log2(std::clamp(static_cast<float>(target_width_) / static_cast<float>(out_width_), 0.25f, 1.0f)) : 0.0f;
        taa_mip_bias_ += fsr_on_ ? kFsrMipBias : 0.0f;
        smaa_ = motion_ && anti_aliasing == AntiAliasing::Smaa;
        keeps_history_ = motion_ && (!host_.paced || show); // paced, frames not shown don't count
        PlaceJitter();
        FindHistory(tick);
        PrepareViews(tick);
        if (!BeginFrame(tick)) {
            return false;
        }
        try {
            if (moment_ == nullptr) {
                // The copies of the screen a lean tick skipped, as its last frame shown made them (Advance).
                for (const TextureId texture : std::exchange(promotions_, {})) {
                    const Image    &made = twins_.at(texture).image;
                    const Image    &canonical = textures_.at(texture);
                    const TexelRect all = {0, 0, canonical.logical_width, canonical.logical_height};
                    Copy(made, all, canonical, all, VK_FILTER_NEAREST);
                }
            }
            PrepareObjects(tick);
            const std::vector<std::uint32_t> &plan = order_.Plan(tick);
            environment_made_ = false;
            probe_drawn_ = -1;
            planar_now_ = planar_.load();
            environment_up_ = EnvironmentUp(tick);
            occlusion_on_ = false;
            if (lean_) {
                // The sun's shadow map isn't the screen: drawn here, it's kept for the frames between ticks, which then draw only the near cascade.
                FindReflection(tick); // this tick's water, not the last frame's, before the casters are posed
                PoseCastersEarly(tick, plan);
                Stamp(kShadowsSpan);
                RenderShadows(tick);
                RenderShelter(tick);
                RenderGroundMap(tick);
                RunTrail(tick);
                RunGrass(tick);
                Stamp(kStarting);
            } else {
                FindReflection(tick);
                PoseCastersEarly(tick, plan);
                Stamp(kShadowsSpan);
                RenderShadows(tick);
                RenderShelter(tick);
                RenderGroundMap(tick);
                RunTrail(tick);
                RunGrass(tick);
                Stamp(kOcclusionSpan);
                RenderOcclusion(tick, plan);
                Stamp(kReflectionSpan);
                RenderReflection(tick, plan);
                Stamp(kProbeSpan);
                RenderProbeFace(tick, plan);
                Stamp(kStarting); // the first pass takes it over
            }
            projecting_ = false;
            prepassed_.assign(tick.meshes.size(), 0);
            prepass_run_.clear();
            const auto plays = [&](std::uint32_t index) {
                const auto *mesh = std::get_if<Tick::Mesh>(&tick.commands[index]);
                if (mesh != nullptr && mesh->index < culled_.size() && culled_[mesh->index] != 0) {
                    return false; // a plant off the screen (FillObject)
                }
                return early_[index] == 0 && (!(lean_ || screen_only_) || RunsLean(tick.commands[index], index));
            };
            for (std::size_t at = 0; at < plan.size(); at++) {
                const std::uint32_t index = plan[at];
                if (!plays(index)) {
                    continue; // played already, before the sun's shadows; or not in a lean frame
                }
                const auto *mesh = std::get_if<Tick::Mesh>(&tick.commands[index]);
                // Foliage's cut-outs one after another in a pass: their depth first, all of them (Run), then each lit against it (EQUAL), so a pixel
                // under many leaves is lit once, not once a leaf.
                if (mesh != nullptr && prepassed_[mesh->index] == 0 && prepass_run_.empty() && Prepasses(tick, mesh->index)) {
                    for (std::size_t next = at; next < plan.size(); next++) {
                        const std::uint32_t later = plan[next];
                        const auto         *step = std::get_if<Tick::Mesh>(&tick.commands[later]);
                        if (!plays(later)) {
                            continue;
                        }
                        if (step == nullptr || tick.passes[later] != tick.passes[index] || !Prepasses(tick, step->index)) {
                            break;
                        }
                        prepass_run_.push_back(step->index);
                    }
                }
                if (projecting_ && (mesh == nullptr || !Pathed(tick.meshes[mesh->index].draw))) {
                    EndProjection(); // the paths' ground laid, the depth is the scene's again
                }
                TimePass(tick.passes[index]);
                playing_pass_ = tick.passes[index];
                // Water drawn one after another reads the one copy of the screen taken before the first (BeginRefraction): anything else may change it.
                if (mesh == nullptr || !tick.meshes[mesh->index].draw.refracts) {
                    refraction_copy_fresh_ = false;
                }
                std::visit([&](const auto &step) { Run(tick, step); }, tick.commands[index]);
            }
            if (projecting_) {
                EndProjection();
            }
            if (keeps_history_) {
                KeepPoses();
            }
            if (moment_ != nullptr) {
                RestorePoses(tick);
                if (depth_owed_ == tick.serial) {
                    depth_owed_ = 0; // answered in this frame
                }
            }
        } catch (...) {
            // Submitted half-drawn, the frame's fence and semaphores end as the next frame expects them. If that fails too, frame_unfinished_ stops the renderer.
            EndFrame();
            history_[0].serial = history_[1].serial = 0; // nothing is to follow a frame half drawn
            throw;
        }
        EndFrame();
        last_drawn_lean_ = lean_;
        frame_continues_ = follows_ != Follows::Nothing; // what ReadMotion says of the images this frame left
        // Paced, a tick's first playing is drawn but never shown, and nor are frames drawn to be read: what's shown follows the frame shown before it.
        if (keeps_history_) {
            history_[history_now_].serial = tick.serial;
            history_now_ ^= 1;
            // The history is what this frame left in it, TAA's, or nothing to
            // follow.
            history_holds_ = taa_ ? AntiAliasing::Taa : fsr_on_ ? AntiAliasing::Fsr : AntiAliasing::Off;
            taa_now_ ^= taa_ ? 1u : 0u;
        }
        return true;
    }

    // How this frame follows the one drawn before it: playing the same tick, the one after it (linked to it), or nothing it can follow.
    void FindHistory(const Tick &tick) {
        follows_ = Follows::Nothing;
        starts_tick_ = moment_ == nullptr;
        if (!motion_) {
            return;
        }
        const History &before = history_[history_now_ ^ 1];
        const Tick    *previous_tick = &tick == newest_ ? before_ : newest_; // a tick's first playing comes before it's the newest
        if (before.serial == 0) {
        } else if (before.serial == tick.serial) {
            follows_ = Follows::SameTick;
        } else if (before.serial == previous_tick->serial && linked_ && !linking_ && !tick.cut && !tick.camera_cut) { // a worker may still be making the link
            follows_ = Follows::NextTick;
            starts_tick_ = true;
        }
        History &now = history_[history_now_];
        now.clips.assign(tick.meshes.size(), Mat4{});
        now.drawn.assign(tick.meshes.size(), 0);
        now.first_position.assign(tick.meshes.size(), 0);
        now.position_count.assign(tick.meshes.size(), 0);
        now.pose_first.assign(tick.mesh_updates.size(), 0);
        now.pose_count.assign(tick.mesh_updates.size(), 0);
        now.positions.clear();
        now.joint_first.assign(tick.mesh_updates.size(), 0);
        now.joint_count.assign(tick.mesh_updates.size(), 0);
        now.joints.clear();
        now.morph_first.assign(tick.mesh_updates.size(), 0);
        now.morph_count.assign(tick.mesh_updates.size(), 0);
        now.morphs.clear();
    }

    // Where the frame before found what this frame's record (or view) is, or -1.
    std::int32_t Earlier(std::span<const std::int32_t> links, std::size_t index) const {
        switch (follows_) {
            case Follows::SameTick:
                return static_cast<std::int32_t>(index);
            case Follows::NextTick:
                return index < links.size() ? links[index] : -1;
            case Follows::Nothing:
                break;
        }
        return -1;
    }

    // Where the frame before placed this view, or where this frame does if it didn't.
    const Mat4 &EarlierView(std::uint32_t view) const {
        const History     &before = history_[history_now_ ^ 1];
        const std::int32_t earlier = Earlier(link_.views, view);
        return earlier >= 0 && static_cast<std::size_t>(earlier) < before.views.size() ? before.views[static_cast<std::size_t>(earlier)] : views_[view];
    }

    bool Moving() const { return moment_ != nullptr && moment_->moving; }

    // What each mesh draw needs on the GPU is plain maths, and nothing in it depends on the others, so this is what's shared out. Only the render thread records commands.
    // The point lights for this frame (lights.glsl): each where it stands at this moment, moved between ticks as meshes are, taken into the eye's space of
    // the scene they light, then sorted into that scene's cells by cluster.comp. They light only the scene of the first light given, and only with linear
    // light, through a perspective (whose eye distance grows along each ray).
    // The sun's cascades for this frame: the view out to the shadow distance cut in three, the nearer slices finer (a blend of even and growing
    // slices, as most engines cut them), each wrapped in a sphere so its size stays as the camera turns, and its middle held to whole texels so
    // the shadows don't crawl as the camera moves. Casters behind the slice, towards the sun, are kept out to kCasterReach. False if the view
    // can't be cut so.
    bool PlaceCascades(const Sun &sun, const Mat4 &view, const Mat4 &projection, const Mat4 &inverse, float near, PointLightHeader *header) {
        constexpr float kSplitBlend = 0.75f;
        constexpr float kCasterReach = 2000.0f;
        const float     length = std::sqrt(sun.direction.x * sun.direction.x + sun.direction.y * sun.direction.y + sun.direction.z * sun.direction.z);
        Mat4            world_from_eye;
        if (!(length > 1e-6f) || !std::isfinite(length) || !std::isfinite(sun.distance) || !Invert(view, &world_from_eye)) {
            return false;
        }
        const float far = std::max(sun.distance, near * 2.0f);
        using V = std::array<float, 3>;
        const auto dot = [](const V &a, const V &b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
        const auto cross = [](const V &a, const V &b) { return V{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; };
        const auto normalised = [&](const V &a) {
            const float l = std::sqrt(dot(a, a));
            return V{a[0] / l, a[1] / l, a[2] / l};
        };
        const auto apply = [](const Mat4 &m, const V &p) {
            return V{m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12], m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13], m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]};
        };
        // The eye point along the ray through this point of the view at this distance (clip w), as cluster.comp finds it.
        const auto along = [&](float x, float y, float distance_) {
            const float ex = inverse[0] * x + inverse[4] * y + inverse[8] * 0.5f + inverse[12];
            const float ey = inverse[1] * x + inverse[5] * y + inverse[9] * 0.5f + inverse[13];
            const float ez = inverse[2] * x + inverse[6] * y + inverse[10] * 0.5f + inverse[14];
            const float ew = inverse[3] * x + inverse[7] * y + inverse[11] * 0.5f + inverse[15];
            const V     eye = {ex / ew, ey / ew, ez / ew};
            const float w = projection[3] * eye[0] + projection[7] * eye[1] + projection[11] * eye[2] + projection[15];
            const float scale = distance_ / w;
            return V{eye[0] * scale, eye[1] * scale, eye[2] * scale};
        };
        // The sun's axes, forward along its light.
        const V f = normalised({sun.direction.x, sun.direction.y, sun.direction.z});
        const V r = normalised(cross(std::abs(f[1]) < 0.99f ? V{0, 1, 0} : V{1, 0, 0}, f));
        const V u = cross(f, r);
        float   start = near;
        for (std::uint32_t c = 0; c < kMostCascades; c++) {
            const float t = static_cast<float>(c + 1) / static_cast<float>(kMostCascades);
            const float split = kSplitBlend * near * std::pow(far / near, t) + (1.0f - kSplitBlend) * (near + (far - near) * t);
            std::array<V, 8> corners;
            V                centre = {0, 0, 0};
            for (int k = 0; k < 8; k++) {
                corners[k] = apply(world_from_eye, along((k & 1) != 0 ? 1.0f : -1.0f, (k & 2) != 0 ? 1.0f : -1.0f, (k & 4) != 0 ? split : start));
                for (int a = 0; a < 3; a++) {
                    centre[a] += corners[k][a] / 8.0f;
                }
            }
            float radius = 0.0f;
            for (const V &corner : corners) {
                const V apart = {corner[0] - centre[0], corner[1] - centre[1], corner[2] - centre[2]};
                radius = std::max(radius, std::sqrt(dot(apart, apart)));
            }
            radius = std::ceil(radius * 16.0f) / 16.0f;
            if (!(radius > 0.0f) || !std::isfinite(radius)) {
                return false;
            }
            if (c > 0 && keep_far_cascades_) {
                // Kept from the tick's first playing, where it was drawn: the camera's moved a little since, so it's taken from the eye as it is now,
                // and where the slice has moved past its edge the pixel looks in the next cascade out (SunReaches).
                cascade_clips_[c] = far_cascades_.clips[c];
                cascade_texels_[c] = far_cascades_.texels[c];
                const Mat4 from_eye = Multiply(cascade_clips_[c], world_from_eye);
                std::memcpy(header->shadow[c], from_eye.data(), sizeof(header->shadow[c]));
                header->shadow_far[c] = split;
                header->shadow_texel[c] = cascade_texels_[c];
                start = split;
                continue;
            }
            const float texel = 2.0f * radius / static_cast<float>(shadow_size_);
            const float cx = std::floor(dot(centre, r) / texel) * texel;
            const float cy = std::floor(dot(centre, u) / texel) * texel;
            const float cz = dot(centre, f);
            const float z_near = cz - radius - kCasterReach;
            const float depth = 2.0f * radius + kCasterReach;
            // World to the cascade's clip: across the sphere, and depth along the light from z_near.
            Mat4 clip = {};
            clip[0] = r[0] / radius;
            clip[4] = r[1] / radius;
            clip[8] = r[2] / radius;
            clip[12] = -cx / radius;
            clip[1] = u[0] / radius;
            clip[5] = u[1] / radius;
            clip[9] = u[2] / radius;
            clip[13] = -cy / radius;
            clip[2] = f[0] / depth;
            clip[6] = f[1] / depth;
            clip[10] = f[2] / depth;
            clip[14] = -z_near / depth;
            clip[15] = 1.0f;
            cascade_clips_[c] = clip;
            cascade_texels_[c] = texel;
            const Mat4 from_eye = Multiply(clip, world_from_eye);
            std::memcpy(header->shadow[c], from_eye.data(), sizeof(header->shadow[c]));
            header->shadow_far[c] = split;
            header->shadow_texel[c] = texel;
            start = split;
        }
        header->shadow_far[3] = far;
        header->shadows = 1;
        header->world_casts = sun.world_casts ? 1u : 0u;
        return true;
    }

    // The tick's contact shadows in the scene the lights light, each where it stands at this moment, in the eye's space: past the most a frame draws,
    // the nearest the camera. The world's up is the first's.
    void PlaceContacts(const Tick &tick, std::uint32_t scene_view, const Mat4 &projection, const Mat4 &view, std::uint8_t *bytes, PointLightHeader *header) {
        placed_contacts_.clear();
        for (std::size_t i = 0; i < tick.contacts.size(); i++) {
            const Tick::ContactRecord &record = tick.contacts[i];
            if (record.view != scene_view || record.projection != projection) {
                continue;
            }
            ContactShadow      shadow = record.shadow;
            const std::int32_t earlier = Moving() && i < link_.contacts.size() ? link_.contacts[i] : -1;
            if (earlier >= 0) {
                // Moved further than its reach in a tick, it jumped: shown where it landed.
                const ContactShadow &before = before_->contacts[static_cast<std::size_t>(earlier)].shadow;
                const float          dx = shadow.position.x - before.position.x;
                const float          dy = shadow.position.y - before.position.y;
                const float          dz = shadow.position.z - before.position.z;
                if (dx * dx + dy * dy + dz * dz <= shadow.radius * shadow.radius) {
                    const float at = moment_->at;
                    const auto  mix = [at](float from, float to) { return from + (to - from) * at; };
                    shadow.position = {mix(before.position.x, shadow.position.x), mix(before.position.y, shadow.position.y), mix(before.position.z, shadow.position.z)};
                    shadow.radius = mix(before.radius, shadow.radius);
                    shadow.strength = mix(before.strength, shadow.strength);
                }
            }
            const Vec3     &p = shadow.position;
            PlacedContact   at = {.shadow = shadow};
            at.eye[0] = view[0] * p.x + view[4] * p.y + view[8] * p.z + view[12];
            at.eye[1] = view[1] * p.x + view[5] * p.y + view[9] * p.z + view[13];
            at.eye[2] = view[2] * p.x + view[6] * p.y + view[10] * p.z + view[14];
            at.nearness = std::max(std::sqrt(at.eye[0] * at.eye[0] + at.eye[1] * at.eye[1] + at.eye[2] * at.eye[2]) - shadow.radius, 0.0f);
            placed_contacts_.push_back(at);
        }
        if (placed_contacts_.empty()) {
            return;
        }
        std::ranges::stable_sort(placed_contacts_, {}, &PlacedContact::nearness);
        const Vec3 &up = placed_contacts_.front().shadow.up;
        header->up[0] = view[0] * up.x + view[4] * up.y + view[8] * up.z;
        header->up[1] = view[1] * up.x + view[5] * up.y + view[9] * up.z;
        header->up[2] = view[2] * up.x + view[6] * up.y + view[10] * up.z;
        const float length = std::sqrt(header->up[0] * header->up[0] + header->up[1] * header->up[1] + header->up[2] * header->up[2]);
        if (!(length > 1e-6f)) {
            return;
        }
        for (int c = 0; c < 3; c++) {
            header->up[c] /= length;
        }
        auto *const out = reinterpret_cast<float *>(bytes + kContactsOffset);
        for (const PlacedContact &at : placed_contacts_) {
            if (header->contacts >= kMostContacts) {
                break;
            }
            float *const place = out + static_cast<std::size_t>(header->contacts) * 8;
            place[0] = at.eye[0];
            place[1] = at.eye[1];
            place[2] = at.eye[2];
            place[3] = at.shadow.radius;
            place[4] = at.shadow.strength;
            place[5] = place[6] = place[7] = 0.0f;
            header->contacts++;
        }
    }

    void PrepareLights(const Tick &tick) {
        lights_on_ = false;
        shadows_on_ = false;
        keep_far_cascades_ = false;
        if (!host_.linear || (tick.point_lights.empty() && !tick.sun && tick.contacts.empty())) {
            return;
        }
        // The scene lit: the sun's camera's, or with no sun the first point light's, or the first contact shadow's.
        const std::uint32_t scene_view = tick.sun ? tick.sun->view : !tick.point_lights.empty() ? tick.point_lights.front().view : tick.contacts.front().view;
        const Mat4         &projection = tick.sun ? tick.sun->projection : !tick.point_lights.empty() ? tick.point_lights.front().projection : tick.contacts.front().projection;
        Mat4                inverse;
        if (projection[15] != 0.0f || projection[11] == 0.0f || !Invert(projection, &inverse)) {
            return;
        }
        // How far from the eye (clip w) the near and far planes lie.
        const auto distance_at = [&](float depth) {
            const float x = inverse[8] * depth + inverse[12];
            const float y = inverse[9] * depth + inverse[13];
            const float z = inverse[10] * depth + inverse[14];
            const float w = inverse[11] * depth + inverse[15];
            return w != 0.0f ? projection[3] * x / w + projection[7] * y / w + projection[11] * z / w + projection[15] : std::numeric_limits<float>::infinity();
        };
        const float a = distance_at(0.0f);
        const float b = distance_at(1.0f);
        const float near = std::min(std::abs(a), std::abs(b));
        float       far = std::max(std::abs(a), std::abs(b));
        if (!(near > 0.0f) || !std::isfinite(near)) {
            return;
        }
        far = std::isfinite(far) ? std::min(far, near * 65536.0f) : near * 65536.0f;
        if (!(far > near * 1.01f)) {
            return;
        }

        auto *const      bytes = static_cast<std::uint8_t *>(PointLights().mapped);
        PointLightHeader header = {};
        const Mat4      &view = views_[scene_view];
        std::memcpy(header.projection, projection.data(), sizeof(header.projection));
        std::memcpy(header.inverse_projection, inverse.data(), sizeof(header.inverse_projection));
        std::memcpy(header.view, view.data(), sizeof(header.view));
        header.near = near;
        header.slice_scale = static_cast<float>(kClusterSlices) / std::log(far / near);
        // Each light where it stands at this moment, in the eye's space, and how near the camera its reach comes: past the most a frame lights, the
        // nearest are kept, so a floor's fires far behind never crowd out those beside the camera; and in that order, so a cell keeps its nearest.
        placed_lights_.clear();
        for (std::size_t i = 0; i < tick.point_lights.size(); i++) {
            const Tick::PointLightRecord &record = tick.point_lights[i];
            if (record.view != scene_view || record.projection != projection) {
                continue;
            }
            PointLight         light = record.light;
            const std::int32_t earlier = Moving() && i < link_.lights.size() ? link_.lights[i] : -1;
            if (earlier >= 0) {
                // Moved further than its reach in a tick, it jumped: shown where it landed.
                const PointLight &before = before_->point_lights[static_cast<std::size_t>(earlier)].light;
                const float       dx = light.position.x - before.position.x;
                const float       dy = light.position.y - before.position.y;
                const float       dz = light.position.z - before.position.z;
                if (dx * dx + dy * dy + dz * dz <= light.range * light.range) {
                    const float at = moment_->at;
                    const auto  mix = [at](float from, float to) { return from + (to - from) * at; };
                    light.position = {mix(before.position.x, light.position.x), mix(before.position.y, light.position.y), mix(before.position.z, light.position.z)};
                    light.color = {mix(before.color.r, light.color.r), mix(before.color.g, light.color.g), mix(before.color.b, light.color.b), 1.0f};
                    light.range = mix(before.range, light.range);
                    light.size = std::min(mix(before.size, light.size), light.range);
                }
            }
            const Vec3 &p = light.position;
            PlacedLight at = {.light = light};
            at.eye[0] = view[0] * p.x + view[4] * p.y + view[8] * p.z + view[12];
            at.eye[1] = view[1] * p.x + view[5] * p.y + view[9] * p.z + view[13];
            at.eye[2] = view[2] * p.x + view[6] * p.y + view[10] * p.z + view[14];
            at.nearness = std::max(std::sqrt(at.eye[0] * at.eye[0] + at.eye[1] * at.eye[1] + at.eye[2] * at.eye[2]) - light.range, 0.0f);
            placed_lights_.push_back(at);
        }
        std::ranges::stable_sort(placed_lights_, {}, &PlacedLight::nearness);
        auto *const lights = reinterpret_cast<float *>(bytes + kPointLightsOffset);
        for (const PlacedLight &at : placed_lights_) {
            if (header.count >= lights_now_) {
                break;
            }
            float *const out = lights + static_cast<std::size_t>(header.count) * 8;
            out[0] = at.eye[0];
            out[1] = at.eye[1];
            out[2] = at.eye[2];
            out[3] = at.light.range;
            out[4] = at.light.color.r;
            out[5] = at.light.color.g;
            out[6] = at.light.color.b;
            out[7] = at.light.size * at.light.size;
            header.count++;
        }
        PlaceContacts(tick, scene_view, projection, view, bytes, &header);
        if (tick.sun && tick.sun->sun.distance > 0.0f && tick.sun->view == scene_view) {
            // Between a tick's frames, the far cascades its first playing drew are kept (RenderShadows), as long as the sun is the same.
            const Sun &sun = tick.sun->sun;
            keep_far_cascades_ = host_.keep_far_cascades && moment_ != nullptr && far_cascades_.serial == tick.serial && far_cascades_.direction.x == sun.direction.x &&
                                 far_cascades_.direction.y == sun.direction.y && far_cascades_.direction.z == sun.direction.z &&
                                 far_cascades_.distance == sun.distance;
            shadows_on_ = PlaceCascades(sun, view, projection, inverse, near, &header);
        }
        std::memcpy(bytes, &header, sizeof(header));
        light_view_ = scene_view;
        light_projection_ = projection;
        light_inverse_ = inverse;
        lights_on_ = true;

        PauseRendering(); // the frame may have begun by clearing the screen
        const VkCommandBuffer commands = frames_[frame_index_].commands;
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_.Cluster());
        const VkDescriptorBufferInfo buffer = {PointLights().buffer, 0, kPointLightBytes};
        VkWriteDescriptorSet         write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = &buffer;
        pipelines_.PushDescriptors()(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_.ClusterLayout(), 0, 1, &write);
        vkCmdDispatch(commands, (kClusterCount + 63) / 64, 1, 1);
        VkMemoryBarrier2 memory = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
        memory.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        memory.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
        memory.dstStageMask = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
        memory.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT;
        VkDependencyInfo dependency = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dependency.memoryBarrierCount = 1;
        dependency.pMemoryBarriers = &memory;
        vkCmdPipelineBarrier2(commands, &dependency);
    }

    // A shadow map, cleared to nothing in the way, ready to sample.
    ShadowMap MakeClearedShadowMap(std::uint32_t size) {
        ShadowMap map = gpu_.MakeShadowMap(size, kMostCascades);
        gpu_.OneShot([&](VkCommandBuffer commands) {
            ShadowBarrier(commands, map, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                          VK_ACCESS_2_TRANSFER_WRITE_BIT);
            const VkClearDepthStencilValue far = {1.0f, 0};
            const VkImageSubresourceRange  all = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, map.count};
            vkCmdClearDepthStencilImage(commands, map.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &far, 1, &all);
            ShadowBarrier(commands, map, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                          VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        });
        return map;
    }

    static void ShadowBarrier(VkCommandBuffer commands, const ShadowMap &map, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access,
                              VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access) {
        VkImageMemoryBarrier2 barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        barrier.srcStageMask = src_stage;
        barrier.srcAccessMask = src_access;
        barrier.dstStageMask = dst_stage;
        barrier.dstAccessMask = dst_access;
        barrier.oldLayout = from;
        barrier.newLayout = to;
        barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = map.image;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, map.count};
        VkDependencyInfo dependency = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dependency.imageMemoryBarrierCount = 1;
        dependency.pImageMemoryBarriers = &barrier;
        vkCmdPipelineBarrier2(commands, &dependency);
    }

    // The shadow map the meshes sample this frame: the sun's, or one that shadows nothing.
    const ShadowMap &SampledShadowMap() const { return shadows_on_ && shadow_map_.image != VK_NULL_HANDLE ? shadow_map_ : shadow_stand_in_; }

    // Whether a mesh casts a shadow from this frame's sun: asked to, solid or a cutout, and of the sun's scene.
    // Water's planar reflection (VulkanHost::planar_reflections, the owner's choice of 2026-11-15): the tick's solid world drawn again, before anything
    // reaches the screen, from the camera mirrored in the plane of the nearest water drawn from what's behind it, into an image half the screen's size,
    // with everything below that plane cut away. Water in that plane reads it where it would have marched over the screen (draw2d.frag with REFRACT).
    // It's drawn through the screen's own mesh path, into a surface: so as the game's surfaces are, without the screen's linear light, sun shadows or
    // point lights, lit by the game's own lights. Each mesh drawn gets a second set of constants, after the tick's own.
    //
    // First, before anything is posed: which water, its plane, and which water reads it.
    void FindReflection(const Tick &tick) {
        reflects_.assign(tick.meshes.size(), 0);
        reflection_water_ = -1;
        if (!planar_now_ || clarity_now_ <= 0.0f || !std::isfinite(clarity_now_) || tick.meshes.size() >= kMostObjects) {
            return;
        }
        // The nearest water: the one that matters most, where the frame's water lies in more than one plane.
        float nearest = -1.0f;
        for (std::size_t index = 0; index < tick.meshes.size(); index++) {
            const Tick::MeshRecord &record = tick.meshes[index];
            Plane                   plane;
            if (IsPlanarWater(record) && record.water_near > nearest && WaterPlane(tick, index, &plane)) {
                nearest = record.water_near;
                reflection_water_ = static_cast<std::int64_t>(index);
                reflection_plane_ = plane;
            }
        }
        if (reflection_water_ < 0) {
            return;
        }
        // Other water in the same plane reads the same reflection; the rest marches over the screen.
        const std::uint32_t view = tick.meshes[static_cast<std::size_t>(reflection_water_)].view;
        for (std::size_t index = 0; index < tick.meshes.size(); index++) {
            Plane other;
            if (IsPlanarWater(tick.meshes[index]) && tick.meshes[index].view == view && WaterPlane(tick, index, &other) && SamePlane(reflection_plane_, other)) {
                reflects_[index] = 1;
            }
        }
    }

    // Whether a mesh, the command's, is drawn into the reflection: the solid world seen by the water's own camera, and the sky.
    bool Mirrored(const Tick &tick, std::uint32_t command, std::size_t index) const {
        if (reflection_water_ < 0 || tick.meshes.size() + index >= kMostObjects) {
            return false;
        }
        const Tick::MeshRecord &record = tick.meshes[index];
        const bool              sky = tick.passes[command] == Pass::Sky;
        return Reflected(record, sky) && (sky || record.view == tick.meshes[static_cast<std::size_t>(reflection_water_)].view);
    }

    void RenderReflection(const Tick &tick, const std::vector<std::uint32_t> &plan) {
        RemakeStaleMips(); // the cutouts it tests read their levels too
        if (reflection_water_ < 0) {
            return;
        }
        const std::size_t       base = tick.meshes.size();
        const Tick::MeshRecord &water = tick.meshes[static_cast<std::size_t>(reflection_water_)];
        PauseRendering();
        Frame                &frame = frames_[frame_index_];
        const VkCommandBuffer commands = frame.commands;
        CopiesDone(commands); // the last frame's water is done reading it
        const std::uint32_t   width = std::max(target_width_ / 2, 1u);
        const std::uint32_t   height = std::max(target_height_ / 2, 1u);
        if (reflection_ == TextureId::None) {
            Placement placement = target_;
            placement.width = width;
            placement.height = height;
            placement.scale_x *= static_cast<float>(width) / static_cast<float>(target_width_);
            placement.scale_y *= static_cast<float>(height) / static_cast<float>(target_height_);
            placement.offset_x *= static_cast<float>(width) / static_cast<float>(target_width_);
            placement.offset_y *= static_cast<float>(height) / static_cast<float>(target_height_);
            Image image = MakeSurfaceImage(placement, true, true);
            ClearNewSurface(commands, image);
            reflection_ = static_cast<TextureId>(++next_texture_);
            textures_[reflection_] = image;
        }
        const Image &image = textures_.at(reflection_);
        const Mat4   mirror = Mirror(reflection_plane_, true);
        // The sky drawn by another camera, around it: its directions mirrored, not its place.
        const Mat4   mirror_turn = Mirror(reflection_plane_, false);
        // The second set of constants: as the screen's, seen in the mirror, cut at the water, and snapped to the reflection's own pixels.
        auto *const                objects = static_cast<std::uint8_t *>(Objects().mapped);
        std::vector<std::uint32_t> drawn;
        bool                       on_screen = true;
        for (const std::uint32_t command : plan) {
            if (const auto *draw_to = std::get_if<Tick::DrawTo>(&tick.commands[command])) {
                on_screen = draw_to->target == TextureId::None;
                continue;
            }
            const auto *mesh = std::get_if<Tick::Mesh>(&tick.commands[command]);
            if (mesh == nullptr || !on_screen || mesh->index >= object_copies_.size() || !Mirrored(tick, command, mesh->index)) {
                continue;
            }
            const Tick::MeshRecord &record = tick.meshes[mesh->index];
            const bool              sky = tick.passes[command] == Pass::Sky;
            ObjectConstants         object = object_copies_[mesh->index];
            const Mat4              world = Multiply(record.draw.projection, object_worlds_[mesh->index]);
            const Mat4 mvp = Multiply(Multiply(Multiply(record.projection, views_[record.view]), sky && record.view != water.view ? mirror_turn : mirror), world);
            std::memcpy(object.mvp, mvp.data(), sizeof(object.mvp));
            object.flags &= ~(kObjectInScene | kObjectPointLights | kObjectWater | kObjectContact);
            // The sky is drawn around the camera, not at its place in the world: it's mirrored, but never cut.
            if (!sky) {
                object.flags |= kObjectClipped;
                // The plane where the object's points are: n . (world p) + d, with the world's matrix transposed onto it.
                const Plane &plane = reflection_plane_;
                for (std::size_t column = 0; column < 4; column++) {
                    object.previous_mvp[column] = world[column * 4 + 0] * plane.n.x + world[column * 4 + 1] * plane.n.y + world[column * 4 + 2] * plane.n.z +
                                                  world[column * 4 + 3] * plane.d;
                }
            }
            object.pixel[0] = 2.0f * image.scale_x / static_cast<float>(image.width) / 16.0f;
            object.pixel[1] = 2.0f * image.scale_y / static_cast<float>(image.height) / 16.0f;
            std::memcpy(objects + (base + mesh->index) * kObjectStride, &object, sizeof(object));
            drawn.push_back(mesh->index);
        }
        if (drawn.empty()) {
            std::ranges::fill(reflects_, 0);
            reflection_water_ = -1;
            return;
        }
        // Cleared clear: where nothing is drawn, the water shows the sky instead (draw2d.frag). Drawn into as a surface, without the screen's
        // first-draw clear, and holding what the screen holds (linear light or not) from the start, so nothing converts it.
        const VkClearColorValue       nothing = {{0.0f, 0.0f, 0.0f, 0.0f}};
        const VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(commands, image.image, VK_IMAGE_LAYOUT_GENERAL, &nothing, 1, &range);
        // Its depth, after the last frame's drawing into it is done: what it held isn't kept.
        Barrier(commands, image.depth, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, 1, kDepthAspects);
        const VkClearDepthStencilValue far = {0.0f, 0}; // reverse depth: 0 is far
        const VkImageSubresourceRange  depth_range = {kDepthAspects, 0, 1, 0, 1};
        vkCmdClearDepthStencilImage(commands, image.depth, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &far, 1, &depth_range);
        Barrier(commands, image.depth, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, 1, kDepthAspects);
        CopiesDone(commands);
        const bool first = first_pass_;
        drawing_to_ = reflection_;
        first_pass_ = false;
        NoteHeld(reflection_, DrawingLinear());
        for (const std::uint32_t index : drawn) {
            const Tick::MeshRecord &record = tick.meshes[index];
            MeshDraw                draw = record.draw;
            // Seen in a mirror, every triangle turns the other way round.
            draw.material.cull = draw.material.cull == Cull::Back ? Cull::Front : draw.material.cull == Cull::Front ? Cull::Back : draw.material.cull;
            if (!record.immediate) {
                const Mesh &mesh = meshes_.at(record.draw.mesh);
                RecordMesh(draw, record.classed, base + index, mesh.vertices.buffer, 0, mesh.indices.buffer, 0, {mesh.vertices.buffer, 0, sizeof(GpuVertex3D)});
                continue;
            }
            if (!PlaceImmediate(tick, index)) {
                continue; // as the screen's draw would be dropped
            }
            const PlacedImmediate &placed = placed_immediates_[index];
            RecordMesh(draw, record.classed, base + index, frame.uploads.buffer, placed.vertex_offset, frame.uploads.buffer, placed.index_offset,
                       {frame.uploads.buffer, placed.vertex_offset, sizeof(GpuVertex3D)});
        }
        PauseRendering();
        drawing_to_ = TextureId::None;
        first_pass_ = first;
        // What it holds, kept for the water: it's drawn anew each frame, so the scene's finish needn't convert it (linear_held_).
        reflection_linear_ = linear_held_.contains(reflection_);
        NoteHeld(reflection_, false);
    }

    // How flat water must be to have a plane: its ripples within this share of its width.
    static constexpr float kWaterFlatness = 0.05f;

    // A plane in the world, n . x + d = 0, n towards the eye.
    struct Plane {
        Vec3  n;
        float d = 0.0f;
    };

    static bool IsPlanarWater(const Tick::MeshRecord &record) {
        return record.draw.refracts && !record.draw.material.lit && record.draw.uv_source == UvSource::Screen && !record.interface_target &&
               record.water_low.x <= record.water_high.x;
    }

    // What the mirror shows: the solid world on the screen, the sky, and nothing of the interface or water.
    static bool Reflected(const Tick::MeshRecord &record, bool sky) {
        const Material &material = record.draw.material;
        if (record.grass || record.draw.shadow_only || record.draw.refracts || record.interface_target || record.interface_depth || !material.writes_color ||
            material.shadow_volume != ShadowVolume::None ||
            record.draw.index_count == 0) {
            return false;
        }
        return sky || record.classed.draw_class == DrawClass::Opaque || record.classed.draw_class == DrawClass::Cutout;
    }

    // The plane a water draw lies in, from its box (flat along one of its object's axes) placed by its matrices, facing its camera.
    bool WaterPlane(const Tick &tick, std::size_t index, Plane *plane) const {
        const Tick::MeshRecord &record = tick.meshes[index];
        const Vec3             &low = record.water_low;
        const Vec3             &high = record.water_high;
        const std::array<float, 3> extent = {high.x - low.x, high.y - low.y, high.z - low.z};
        const std::size_t          axis = static_cast<std::size_t>(std::ranges::min_element(extent) - extent.begin());
        const float                widest = std::ranges::max(extent);
        if (!(widest > 0.0f) || extent[axis] > widest * kWaterFlatness) {
            return false;
        }
        const Mat4  world = Multiply(record.draw.projection, object_worlds_[index]);
        const auto  column = [&](std::size_t c) { return Vec3{world[c * 4], world[c * 4 + 1], world[c * 4 + 2]}; };
        const Vec3  a = column((axis + 1) % 3);
        const Vec3  b = column((axis + 2) % 3);
        Vec3        n = {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
        const float length = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        if (!(length > 1e-12f) || !std::isfinite(length)) {
            return false;
        }
        n = {n.x / length, n.y / length, n.z / length};
        const Vec3 centre = {(low.x + high.x) * 0.5f, (low.y + high.y) * 0.5f, (low.z + high.z) * 0.5f};
        const Vec3 point = {world[0] * centre.x + world[4] * centre.y + world[8] * centre.z + world[12], world[1] * centre.x + world[5] * centre.y + world[9] * centre.z + world[13],
                            world[2] * centre.x + world[6] * centre.y + world[10] * centre.z + world[14]};
        float d = -(n.x * point.x + n.y * point.y + n.z * point.z);
        Mat4  eye_to_world{};
        if (!Invert(views_[record.view], &eye_to_world)) {
            return false;
        }
        const Vec3 eye = {eye_to_world[12], eye_to_world[13], eye_to_world[14]};
        if (n.x * eye.x + n.y * eye.y + n.z * eye.z + d < 0.0f) {
            n = {-n.x, -n.y, -n.z};
            d = -d;
        }
        *plane = {n, d};
        return true;
    }

    // Two water planes close enough to share one reflection: facing alike, and 15 centimetres apart at most.
    bool SamePlane(const Plane &a, const Plane &b) const {
        const float metre = host_.world_units_per_metre > 0.0f && std::isfinite(host_.world_units_per_metre) ? host_.world_units_per_metre : 1.0f;
        return a.n.x * b.n.x + a.n.y * b.n.y + a.n.z * b.n.z > 0.9999f && std::abs(a.d - b.d) < 0.15f * metre;
    }

    // Reflection in the plane: x - 2 (n . x + d) n, as a matrix of columns; without its place, directions alone are turned.
    static Mat4 Mirror(const Plane &plane, bool place) {
        const Vec3 &n = plane.n;
        const float d = place ? plane.d : 0.0f;
        return {1.0f - 2.0f * n.x * n.x, -2.0f * n.y * n.x,        -2.0f * n.z * n.x,        0.0f,
                -2.0f * n.x * n.y,       1.0f - 2.0f * n.y * n.y,  -2.0f * n.z * n.y,        0.0f,
                -2.0f * n.x * n.z,       -2.0f * n.y * n.z,        1.0f - 2.0f * n.z * n.z,  0.0f,
                -2.0f * d * n.x,         -2.0f * d * n.y,          -2.0f * d * n.z,          1.0f};
    }

    bool Casts(const Tick::MeshRecord &record, std::size_t index) const {
        const DrawClass draw_class = record.classed.draw_class;
        // Cut at its height, without clip distances: nothing rather than its ceiling over everything.
        const bool cut = record.draw.cast_up.x != 0.0f || record.draw.cast_up.y != 0.0f || record.draw.cast_up.z != 0.0f;
        return record.draw.casts_shadow && index < kMostObjects && (draw_class == DrawClass::Opaque || draw_class == DrawClass::Cutout) &&
               record.view == light_view_ && record.projection == light_projection_ && record.draw.index_count > 0 && (!cut || gpu_.ClipDistance());
    }

    // Poses before the sun's shadows the meshes that cast them, so a shadow has its body's pose: each caster's mesh posed once in the tick, and not drawn
    // before its pose, is posed now rather than where the tick posed it, which comes to the same for everything drawn. A mesh posed several times in a
    // tick (one model drawn in several poses) keeps the pose it holds as the frame begins.
    void PoseCastersEarly(const Tick &tick, const std::vector<std::uint32_t> &plan) {
        early_.assign(tick.commands.size(), 0);
        placed_immediates_.assign(tick.meshes.size(), {}); // every frame: offsets from another frame mean nothing
        if (!shadows_on_ && reflection_water_ < 0 && !occluding_) {
            return;
        }
        std::unordered_map<std::uint64_t, int> poses; // a mesh's poses in the tick; -1 where it's drawn before one
        std::unordered_set<std::uint64_t>      drawn;
        std::unordered_set<std::uint64_t>      casting;
        for (const std::uint32_t index : plan) {
            const Tick::Command &command = tick.commands[index];
            if (const auto *update = std::get_if<Tick::UpdateMesh>(&command)) {
                const auto mesh = static_cast<std::uint64_t>(tick.mesh_updates[update->index].mesh);
                int       &count = poses[mesh];
                count = drawn.contains(mesh) || count < 0 ? -1 : count + 1;
            } else if (const auto *step = std::get_if<Tick::Mesh>(&command)) {
                const Tick::MeshRecord &record = tick.meshes[step->index];
                if (!record.immediate) {
                    const auto mesh = static_cast<std::uint64_t>(record.draw.mesh);
                    drawn.insert(mesh);
                    // Posed early for the sun's shadow, and for water's reflection and ambient occlusion, drawn too before the screen.
                    if ((shadows_on_ && Casts(record, step->index)) || Mirrored(tick, index, step->index) || Occludes(tick, index, step->index)) {
                        casting.insert(mesh);
                    }
                }
            }
        }
        for (const std::uint32_t index : plan) {
            if (const auto *update = std::get_if<Tick::UpdateMesh>(&tick.commands[index])) {
                const auto mesh = static_cast<std::uint64_t>(tick.mesh_updates[update->index].mesh);
                if (casting.contains(mesh) && poses[mesh] == 1) {
                    Run(tick, *update);
                    early_[index] = 1;
                }
            }
        }
    }

    // A mesh drawn as depth alone (the sun's casters, ambient occlusion's depth first): where its vertices and indices are.
    struct DepthDraw {
        std::size_t  index = 0;
        VkBuffer     vertices = VK_NULL_HANDLE;
        VkDeviceSize vertex_offset = 0;
        VkBuffer     indices = VK_NULL_HANDLE;
        VkDeviceSize index_offset = 0;
        bool         character = false; // ambient occlusion's depth: drawn in the characters' pass, marked so in its mask
    };

    bool PlaceForDepth(const Tick &tick, std::size_t index, DepthDraw *draw) {
        const Tick::MeshRecord &record = tick.meshes[index];
        if (!record.immediate) {
            const Mesh &mesh = meshes_.at(record.draw.mesh);
            *draw = {index, mesh.vertices.buffer, 0, mesh.indices.buffer, 0};
            return true;
        }
        if (!PlaceImmediate(tick, index)) {
            return false;
        }
        const VkBuffer         uploads = frames_[frame_index_].uploads.buffer;
        const PlacedImmediate &placed = placed_immediates_[index];
        *draw = {index, uploads, placed.vertex_offset, uploads, placed.index_offset};
        return true;
    }

    // One mesh as depth alone, through the bound depth pipeline (ShadowLayout), from its object to clip: a cutout only where its alpha passes, by the
    // screen's own rules. As a caster, cut at its height (MeshDraw::cast_height), with object_world its object's place in the world.
    void DrawDepth(VkCommandBuffer commands, const Tick &tick, const DepthDraw &draw, const Mat4 &clip, const Mat4 *object_world = nullptr) {
        const Tick::MeshRecord &record = tick.meshes[draw.index];
        const Material         &material = record.draw.material;
        const bool              textured = material.albedo != TextureId::None;
        const Image            &image = Current(textured ? material.albedo : white_);
        const bool              cutout = record.classed.draw_class == DrawClass::Cutout && textured;
        const bool              texture_alpha = image.has_alpha && !material.ignore_texture_alpha;
        ShadowConstants         constants = {};
        std::memcpy(constants.clip, clip.data(), sizeof(constants.clip));
        constants.alpha_reference = record.classed.rule == ClassRule::SoftEdges || material.alpha_test == AlphaTest::Always ? 0.5f : material.alpha_reference;
        constants.flags = (cutout ? kShadowCutout : 0u) | (record.draw.vertex_colors ? kShadowVertexAlpha : 0u) | (texture_alpha ? 0u : kShadowNoTextureAlpha) |
                          (material.black_is_clear ? kShadowBlackIsClear : 0u) | (draw.character ? kShadowCharacter : 0u) |
                          (cutout && CoverageOn() ? kShadowKeepCoverage : 0u);
        constants.missing_alpha = material.missing_alpha;
        constants.opacity = record.draw.opacity;
        if (const std::optional<SwayNow> sway = SwayFor(tick, record.draw, record.draw.transform)) {
            constants.flags |= kShadowSway | (record.draw.sway.leaves ? kShadowSwayLeaves : 0u) | (record.draw.sway.strand_cells > 0 ? kShadowSwayStrands : 0u);
            constants.sway[0] = sway->bend_now.x;
            constants.sway[1] = sway->bend_now.y;
            constants.sway[2] = sway->bend_now.z;
            constants.sway[3] = record.draw.sway.strand_cells > 0 ? static_cast<float>(record.draw.sway.strand_cells) : record.draw.sway.base.y;
            constants.sway_shape[0] = record.draw.sway.height;
            constants.sway_shape[1] = sway->flutter_now;
            constants.sway_shape[2] = sway->time_now;
        }
        const Vec3 &up = record.draw.cast_up;
        if (object_world != nullptr && (up.x != 0.0f || up.y != 0.0f || up.z != 0.0f)) {
            // The world's plane up . x - height = 0 in the object: (up, -height) through each of the object's columns.
            for (int column = 0; column < 4; column++) {
                const float *c = object_world->data() + column * 4;
                constants.cut[column] = up.x * c[0] + up.y * c[1] + up.z * c[2] - record.draw.cast_height * c[3];
            }
        }
        const VkDescriptorImageInfo albedo = {pipelines_.SamplerFor(material), image.view, image.surface ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet        write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo = &albedo;
        pipelines_.PushDescriptors()(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.ShadowLayout(), 0, 1, &write);
        vkCmdPushConstants(commands, pipelines_.ShadowLayout(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(constants), &constants);
        vkCmdBindVertexBuffers(commands, 0, 1, &draw.vertices, &draw.vertex_offset);
        vkCmdBindIndexBuffer(commands, draw.indices, draw.index_offset, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(commands, record.draw.index_count, 1, record.draw.first_index, 0, 0);
    }

    // The least slant a light is matched at on the ground (the linear light's fill, in FillObject): the lowest the towns' sun falls (Chronicle holds
    // it at 27 degrees). Matched at a slant, a light is never stronger than matched squarely (the encoding curves up), and the floor keeps one near
    // level, or below it, from losing much of its light on what faces it.
    static constexpr float kLeastStrike = 0.454f; // sin(27 degrees)

    // Ambient occlusion (step 9, the owner's decision of 2026-11-15): around a pixel, how much of the ambient its surroundings block, in corners and
    // where things meet. What's lit in linear light gets less of every light that casts no real shadow (draw2d.frag, OcclusionReaches): the ambient,
    // fires and lamps, and lights the sun's shadow map doesn't shade; never the sun's light where its shadows fall.
    static constexpr float kOcclusionMostPixels = 32.0f; // the furthest out a sample goes, in the half-size picture's texels
    static constexpr float kOcclusionTolerance = 0.1f;   // the blur's: other texels within this share of a texel's eye distance count

    // Whether a mesh is drawn into ambient occlusion's depth: the solid world of its camera (the reflection's own rule, without the sky), drawn on
    // the screen, but for cutouts (the owner's decision of 2026-12-07). Grass and leaves are sheets, often lying in or along the ground, which a
    // depth-only occlusion takes for walls: where one dips into the ground its half-size texels mix with the ground's, the surface worked out there
    // tilts, and the ground beside it went black in specks and blotches. They still take the occlusion of what's around them where they lie on it.
    // A volume of cards (MeshDraw::volume: a generated plant's crown) isn't a sheet: it occludes as a solid does, its cards cut by their alpha.
    bool Occludes(const Tick &tick, std::uint32_t command, std::size_t index) const {
        const Tick::MeshRecord &record = tick.meshes[index];
        return occluding_ && index < kMostObjects && tick.passes[command] != Pass::Sky && Reflected(record, false) &&
               (record.classed.draw_class != DrawClass::Cutout || record.draw.volume) && !record.draw.thin && record.view == occlusion_view_ &&
               record.projection == occlusion_projection_;
    }

    // Before anything reaches the screen: the solid world drawn again as depth alone at half the screen's size (the screen's own depth isn't whole
    // until the frame is drawn, and its order is the game's), the occlusion worked out from it, and blurred.
    void RenderOcclusion(const Tick &tick, const std::vector<std::uint32_t> &plan) {
        RemakeStaleMips(); // the cutouts it tests read their levels too
        if (!occluding_ || target_width_ < 2 || target_height_ < 2) {
            return;
        }
        std::vector<DepthDraw> draws;
        bool                   on_screen = true;
        for (const std::uint32_t command : plan) {
            if (const auto *draw_to = std::get_if<Tick::DrawTo>(&tick.commands[command])) {
                on_screen = draw_to->target == TextureId::None;
                continue;
            }
            const auto *mesh = std::get_if<Tick::Mesh>(&tick.commands[command]);
            DepthDraw   draw;
            if (mesh != nullptr && on_screen && Occludes(tick, command, mesh->index) && PlaceForDepth(tick, mesh->index, &draw)) {
                draw.character = tick.passes[command] == Pass::Characters;
                draws.push_back(draw);
            }
        }
        if (draws.empty()) {
            return;
        }
        PauseRendering();
        const VkCommandBuffer commands = frames_[frame_index_].commands;
        CopiesDone(commands); // the last frame's meshes are done reading the occlusion
        const std::uint32_t width = (target_width_ + 1) / 2;
        const std::uint32_t height = (target_height_ + 1) / 2;
        if (occlusion_depth_.image == VK_NULL_HANDLE) {
            occlusion_depth_ = gpu_.MakeImage(width, height, 1, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, kShadowFormat);
        }
        MakeWorkImage(commands, occlusion_mask_, width, height, 0);
        MakeWorkImage(commands, occlusion_raw_, width, height, 0);
        MakeWorkImage(commands, occlusion_, width, height, 0);
        Barrier(commands, occlusion_depth_.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
                VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, 1, VK_IMAGE_ASPECT_DEPTH_BIT);
        VkRenderingAttachmentInfo depth = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        depth.imageView = occlusion_depth_.view;
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depth.clearValue.depthStencil = {0.0f, 0}; // reverse depth: 0 is far
        // A character's own hat and hair would darken its face in blotches: which pixels are characters, so occlusion.frag can leave a
        // character's cover of itself (and of another) out, and a character is darkened only by the world.
        VkRenderingAttachmentInfo mask = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        mask.imageView = occlusion_mask_.view;
        mask.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        mask.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        mask.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        mask.clearValue.color = VkClearColorValue{{0.0f, 0.0f, 0.0f, 0.0f}};
        VkRenderingInfo rendering = {VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea.extent = {width, height};
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &mask;
        rendering.pDepthAttachment = &depth;
        vkCmdBeginRendering(commands, &rendering);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.OcclusionDepth());
        const VkViewport viewport = {0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
        const VkRect2D   scissor = {{0, 0}, {width, height}};
        vkCmdSetViewport(commands, 0, 1, &viewport);
        vkCmdSetScissor(commands, 0, 1, &scissor);
        vkCmdSetDepthBias(commands, 0.0f, 0.0f, 0.0f);
        const Mat4 &view = views_[occlusion_view_];
        for (const DepthDraw &draw : draws) {
            const Tick::MeshRecord &record = tick.meshes[draw.index];
            DrawDepth(commands, tick, draw, Multiply(Multiply(Multiply(record.projection, view), record.draw.projection), object_worlds_[draw.index]));
        }
        vkCmdEndRendering(commands);
        CopiesDone(commands); // the mask, for the occlusion
        Barrier(commands, occlusion_depth_.image, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, 1, VK_IMAGE_ASPECT_DEPTH_BIT);
        const float metre = host_.world_units_per_metre > 0.0f && std::isfinite(host_.world_units_per_metre) ? host_.world_units_per_metre : 1.0f;
        OcclusionConstants constants = {};
        std::memcpy(constants.unproject, occlusion_inverse_.data(), sizeof(constants.unproject));
        constants.pixel[0] = 1.0f / static_cast<float>(width);
        constants.pixel[1] = 1.0f / static_cast<float>(height);
        constants.radius = (host_.occlusion_radius > 0.0f && std::isfinite(host_.occlusion_radius) ? host_.occlusion_radius : 1.0f) * metre;
        constants.strength = host_.occlusion_strength >= 0.0f && std::isfinite(host_.occlusion_strength) ? host_.occlusion_strength : 2.0f; // 0 darkens nothing
        constants.pixels_per_unit = std::abs(occlusion_projection_[5]) * static_cast<float>(height) * 0.5f;
        constants.most_pixels = kOcclusionMostPixels;
        Material point;
        point.filter = Filter::Nearest;
        point.wrap_u = point.wrap_v = Wrap::Clamp;
        const VkSampler                            nearest = pipelines_.SamplerFor(point);
        const std::array<VkDescriptorImageInfo, 2> from_depth = {
            {{nearest, occlusion_depth_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {nearest, occlusion_mask_.view, VK_IMAGE_LAYOUT_GENERAL}}};
        FramePass(commands, occlusion_raw_, pipelines_.Occlusion(), from_depth, constants, false);
        const std::array<VkDescriptorImageInfo, 1> from_raw = {{{nearest, occlusion_raw_.view, VK_IMAGE_LAYOUT_GENERAL}}};
        FramePass(commands, occlusion_, pipelines_.OcclusionBlur(), from_raw, OcclusionBlurConstants{kOcclusionTolerance}, false);
        occlusion_on_ = true;
    }

    // The settings a frame is drawn with, taken as a frame begins anew (not one going on from a lean playing), so a frame has one of each. A shadow map
    // of another size is made again when next wanted, its cascades all drawn again, once nothing in flight samples the old one.
    void TakeQualitySettings() {
        const std::uint32_t size = std::clamp(shadow_size_wanted_.load(), kLeastShadowSize, kMostShadowSize);
        if (size != shadow_size_) {
            if (shadow_map_.image != VK_NULL_HANDLE) {
                Check(vkDeviceWaitIdle(gpu_.Device()), "vkDeviceWaitIdle");
                gpu_.DestroyShadowMap(shadow_map_);
            }
            shadow_size_ = size;
            far_cascades_ = {};
        }
        occlusion_now_ = occlusion_wanted_.load();
        const float bloom = bloom_wanted_.load();
        bloom_now_ = std::isfinite(bloom) ? std::max(bloom, 0.0f) : 0.0f;
        const float clarity = clarity_wanted_.load();
        clarity_now_ = std::isfinite(clarity) ? std::max(clarity, 0.0f) : 0.0f;
        lights_now_ = std::min(lights_wanted_.load(), kMostPointLights);
    }

    // Draws this frame's sun's casters into its cascades, before anything is drawn on the screen, each where it stands at this moment. A posed mesh
    // casts the pose its mesh holds as the frame begins; a mesh made anew each tick, its own vertices. Between a tick's frames only the near cascade is
    // drawn again (keep_far_cascades_): the far ones, where shadows are small and what casts them moves little in a tick, keep what the tick's first
    // playing drew, as modern engines refresh their far cascades less often (step 12).
    void RenderShadows(const Tick &tick) {
        RemakeStaleMips(); // the cutouts it tests read their levels too
        if (!shadows_on_) {
            return;
        }
        if (shadow_map_.image == VK_NULL_HANDLE) {
            shadow_map_ = gpu_.MakeShadowMap(shadow_size_, kMostCascades);
        }
        PauseRendering();
        Frame                &frame = frames_[frame_index_];
        const VkCommandBuffer commands = frame.commands;
        std::vector<DepthDraw> casters;
        for (std::size_t index = 0; index < tick.meshes.size(); index++) {
            DepthDraw caster;
            if (Casts(tick.meshes[index], index) && PlaceForDepth(tick, index, &caster)) {
                casters.push_back(caster);
            }
        }

        // Whatever sampled it last frame is done with it before it's drawn again; what it held is kept only where far cascades are.
        const bool keep = keep_far_cascades_;
        ShadowBarrier(commands, shadow_map_, keep ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                      VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
                      VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                      VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        const VkExtent2D extent = {shadow_map_.size, shadow_map_.size};
        const VkViewport viewport = {0.0f, 0.0f, static_cast<float>(extent.width), static_cast<float>(extent.height), 0.0f, 1.0f};
        const VkRect2D   scissor = {{0, 0}, extent};
        for (std::uint32_t cascade = 0; cascade < (keep ? 1u : shadow_map_.count); cascade++) {
            VkRenderingAttachmentInfo depth = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            depth.imageView = shadow_map_.layers[cascade];
            depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            depth.clearValue.depthStencil = {1.0f, 0};
            VkRenderingInfo rendering = {VK_STRUCTURE_TYPE_RENDERING_INFO};
            rendering.renderArea = scissor;
            rendering.layerCount = 1;
            rendering.pDepthAttachment = &depth;
            vkCmdBeginRendering(commands, &rendering);
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.Shadow());
            vkCmdSetViewport(commands, 0, 1, &viewport);
            vkCmdSetScissor(commands, 0, 1, &scissor);
            // Pushed back by a texel's worth, and more where the surface turns from the sun, so a surface doesn't shadow itself.
            vkCmdSetDepthBias(commands, 1.0f, 0.0f, 1.5f);
            for (const DepthDraw &caster : casters) {
                DrawDepth(commands, tick, caster, Multiply(cascade_clips_[cascade], object_worlds_[caster.index]), &object_worlds_[caster.index]);
            }
            vkCmdEndRendering(commands);
        }
        ShadowBarrier(commands, shadow_map_, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                      VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        if (!keep && tick.sun) {
            far_cascades_ = {.serial = tick.serial,
                             .direction = tick.sun->sun.direction,
                             .distance = tick.sun->sun.distance,
                             .clips = cascade_clips_,
                             .texels = cascade_texels_};
        }
    }

    // The wind's shelter (Renderer::Shelter): the map's surfaces that cover the wind (MeshDraw::shelters) round the world's camera, drawn from straight
    // above as depth, the highest surface at each texel the nearest, and read back for the CPU (CollectShelter). Drawn again once a tick at most:
    // when the camera has gone a quarter of the way to its edge, else every kShelterTicks, so a town Georama has changed shows within half a second.
    // A rain or wind occlusion map, as modern games keep one.
    void RenderShelter(const Tick &tick) {
        if (tick.serial == shelter_serial_) {
            return;
        }
        Mat4 world_from_eye{};
        if (!tick.sun || tick.sun->view >= tick.views.size() || !Invert(tick.views[tick.sun->view], &world_from_eye)) {
            ForgetShelter(); // no world to shelter: what the last place's map said mustn't carry over to another's coordinates
            return;
        }
        const float metre = host_.world_units_per_metre > 0.0f ? host_.world_units_per_metre : 1.0f;
        const float reach = kShelterReach * metre;
        const float eye_x = world_from_eye[12];
        const float eye_y = world_from_eye[13];
        const float eye_z = world_from_eye[14];
        const float moved = std::max({std::abs(eye_x - shelter_drawn_.x), std::abs(eye_z - shelter_drawn_.z), std::abs(eye_y - shelter_drawn_.eye_y)});
        // A tick that doesn't follow from the one before may be another place at the same coordinates: the last place's map is forgotten,
        // everywhere open until this one's comes back.
        if (tick.cut || tick.camera_cut) {
            ForgetShelter();
        } else if (shelter_serial_ != 0 && moved < 0.25f * reach && tick.serial < shelter_serial_ + kShelterTicks) {
            return;
        }
        shelter_serial_ = tick.serial;
        std::vector<DepthDraw> covers;
        for (std::size_t index = 0; index < tick.meshes.size(); index++) {
            const Tick::MeshRecord &record = tick.meshes[index];
            const DrawClass         draw_class = record.classed.draw_class;
            DepthDraw               cover;
            // Cut at its height where it's given one (MeshDraw::cast_up), as the sun's casters are: a room's ceiling covers nothing.
            const Vec3 &up = record.draw.cast_up;
            const bool  cut = up.x != 0.0f || up.y != 0.0f || up.z != 0.0f;
            if (record.draw.shelters && index < kMostObjects && record.draw.index_count > 0 && (draw_class == DrawClass::Opaque || draw_class == DrawClass::Cutout) &&
                (!cut || gpu_.ClipDistance()) && PlaceForDepth(tick, index, &cover)) {
                covers.push_back(cover);
            }
        }
        if (covers.empty()) {
            ForgetShelter(); // nothing of a map: open everywhere
            return;
        }
        // On the map's texels, so the map doesn't shimmer as the camera moves; depth 0 at top, downwards over span.
        const float  texel = 2.0f * reach / static_cast<float>(kShelterSize);
        ShelterPlace place;
        place.x = std::floor(eye_x / texel) * texel;
        place.z = std::floor(eye_z / texel) * texel;
        place.eye_y = eye_y;
        place.top = eye_y + kShelterAbove * metre;
        place.span = (kShelterAbove + kShelterBelow) * metre;
        place.reach = reach;
        place.metre = metre;
        place.generation = ++shelter_generation_;
        Mat4 clip = {};
        clip[0] = 1.0f / reach;
        clip[12] = -place.x / reach;
        clip[9] = 1.0f / reach;
        clip[13] = -place.z / reach;
        clip[6] = -1.0f / place.span;
        clip[14] = place.top / place.span;
        clip[15] = 1.0f;

        if (shelter_map_.image == VK_NULL_HANDLE) {
            shelter_map_ = gpu_.MakeShadowMap(kShelterSize, 1, true);
        }
        Frame &frame = frames_[frame_index_];
        if (frame.shelter_read.buffer == VK_NULL_HANDLE) {
            frame.shelter_read = gpu_.MakeBuffer(static_cast<VkDeviceSize>(kShelterSize) * kShelterSize * sizeof(float), VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                                 Gpu::Placement::Readback);
        }
        PauseRendering();
        const VkCommandBuffer commands = frame.commands;
        ShadowBarrier(commands, shelter_map_, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0,
                      VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                      VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        const VkExtent2D extent = {kShelterSize, kShelterSize};
        const VkViewport viewport = {0.0f, 0.0f, static_cast<float>(extent.width), static_cast<float>(extent.height), 0.0f, 1.0f};
        const VkRect2D   scissor = {{0, 0}, extent};
        VkRenderingAttachmentInfo depth = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        depth.imageView = shelter_map_.layers[0];
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depth.clearValue.depthStencil = {1.0f, 0};
        VkRenderingInfo rendering = {VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea = scissor;
        rendering.layerCount = 1;
        rendering.pDepthAttachment = &depth;
        vkCmdBeginRendering(commands, &rendering);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.Shadow());
        vkCmdSetViewport(commands, 0, 1, &viewport);
        vkCmdSetScissor(commands, 0, 1, &scissor);
        vkCmdSetDepthBias(commands, 0.0f, 0.0f, 0.0f);
        for (const DepthDraw &cover : covers) {
            DrawDepth(commands, tick, cover, Multiply(clip, object_worlds_[cover.index]), &object_worlds_[cover.index]);
        }
        vkCmdEndRendering(commands);
        ShadowBarrier(commands, shelter_map_, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                      VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        VkBufferImageCopy copy = {};
        copy.imageSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
        copy.imageExtent = {kShelterSize, kShelterSize, 1};
        vkCmdCopyImageToBuffer(commands, shelter_map_.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, frame.shelter_read.buffer, 1, &copy);
        CopiesDone(commands, VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
        // Left to be sampled: grass and plants will read it on the GPU.
        ShadowBarrier(commands, shelter_map_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                      VK_ACCESS_2_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        frame.shelter_waiting = place;
        shelter_drawn_ = place;
    }

    // The ground grass grows from (ground_map.vert, ground_map.frag), each level of it: the map's surfaces round the world's camera from straight
    // above, as the shelter is drawn, the highest near-level one at each texel with its colour and the grass's height there, so the dirt laid over
    // grass, a roof's floor or a deck keeps grass off. Drawn again every tick: the game draws only the map's pieces in view.
    void RenderGroundMap(const Tick &tick) {
        const bool grows = std::ranges::any_of(tick.meshes, [](const Tick::MeshRecord &record) { return record.draw.grass_height > 0.0f; });
        Mat4       world_from_eye{};
        if (!grows || !tick.sun || tick.sun->view >= tick.views.size() || !Invert(tick.views[tick.sun->view], &world_from_eye)) {
            return;
        }
        for (GroundLevel &level : ground_) {
            RenderGroundLevel(tick, world_from_eye, level);
        }
    }

    void RenderGroundLevel(const Tick &tick, const Mat4 &world_from_eye, GroundLevel &level) {
        if (tick.serial == level.serial) {
            return;
        }
        const float metre = host_.world_units_per_metre > 0.0f ? host_.world_units_per_metre : 1.0f;
        const float reach = level.reach * metre;
        const float eye_x = world_from_eye[12];
        const float eye_y = world_from_eye[13];
        const float eye_z = world_from_eye[14];
        const float moved = std::max({std::abs(eye_x - level.place.x), std::abs(eye_z - level.place.z), std::abs(eye_y - level.place.eye_y)});
        // The game draws only the map's pieces in view, and the map is drawn from them: drawn again each tick, so ground just turned into view has
        // its grass at once, rather than popping in when the map next follows the camera.
        (void)moved;
        level.serial = tick.serial;
        const float        texel = 2.0f * reach / static_cast<float>(level.size);
        const GroundLevel *over = level.beneath >= 0 ? &ground_[static_cast<std::size_t>(level.beneath)] : nullptr;
        if (over != nullptr && (!over->valid || over->serial != tick.serial)) {
            return; // peeled under a layer this tick hasn't drawn
        }
        ShelterPlace place;
        place.x = std::floor(eye_x / texel) * texel;
        place.z = std::floor(eye_z / texel) * texel;
        place.eye_y = eye_y;
        place.top = eye_y + level.above * metre;
        place.span = (level.above + level.below) * metre;
        if (tick.grass_ceiling && *tick.grass_ceiling < place.top) {
            // Under a dungeon's canopy: the map's depth starts at the ceiling, so what's over it (the canopy) is outside and the floor shows.
            place.span = std::max(place.span - (place.top - *tick.grass_ceiling), metre);
            place.top = *tick.grass_ceiling;
        }
        place.reach = reach;
        place.metre = metre;
        if (over != nullptr) {
            place = over->place; // on the same texels
        }
        Mat4 clip = {};
        clip[0] = 1.0f / reach;
        clip[12] = -place.x / reach;
        clip[9] = 1.0f / reach;
        clip[13] = -place.z / reach;
        clip[6] = -1.0f / place.span;
        clip[14] = place.top / place.span;
        clip[15] = 1.0f;

        if (level.color.image == VK_NULL_HANDLE) {
            level.color = gpu_.MakeImage(level.size, level.size, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, kGroundFormat);
            level.depth = gpu_.MakeShadowMap(level.size, 1);
        }
        PauseRendering();
        const VkCommandBuffer commands = frames_[frame_index_].commands;
        Barrier(commands, level.color.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        ShadowBarrier(commands, level.depth, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0,
                      VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                      VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        const VkExtent2D extent = {level.size, level.size};
        const VkViewport viewport = {0.0f, 0.0f, static_cast<float>(extent.width), static_cast<float>(extent.height), 0.0f, 1.0f};
        const VkRect2D   scissor = {{0, 0}, extent};
        VkRenderingAttachmentInfo color = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        color.imageView = level.color.view;
        color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        color.clearValue.color = {{0.0f, 0.0f, 0.0f, 0.0f}};
        VkRenderingAttachmentInfo depth = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        depth.imageView = level.depth.layers[0];
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depth.clearValue.depthStencil = {1.0f, 0};
        VkRenderingInfo rendering = {VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea = scissor;
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &color;
        rendering.pDepthAttachment = &depth;
        vkCmdBeginRendering(commands, &rendering);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.GroundMap());
        vkCmdSetViewport(commands, 0, 1, &viewport);
        vkCmdSetScissor(commands, 0, 1, &scissor);
        vkCmdSetDepthBias(commands, 0.0f, 0.0f, 0.0f);
        for (std::size_t index = 0; index < tick.meshes.size(); index++) {
            const Tick::MeshRecord &record = tick.meshes[index];
            const DrawClass         draw_class = record.classed.draw_class;
            DepthDraw               ground;
            const bool              path = Pathed(record.draw);
            if (!record.draw.shelters || index >= kMostObjects || record.draw.index_count == 0 ||
                (draw_class != DrawClass::Opaque && draw_class != DrawClass::Cutout && !path && !(draw_class == DrawClass::Transparent && record.draw.grass_when_blended && record.draw.edge_noise == 0.0f)) || !PlaceForDepth(tick, index, &ground)) {
                continue;
            }
            const Material &material = record.draw.material;
            const bool      textured = material.albedo != TextureId::None;
            const Image    &image = Current(textured ? material.albedo : white_);
            GroundMapConstants constants = {};
            const Mat4         to_map = Multiply(clip, object_worlds_[index]);
            std::memcpy(constants.clip, to_map.data(), sizeof(constants.clip));
            // The tint is the light's (the grass's draw keeps the ground's): left out here. Its fourth, peeled, the gap to the layer above.
            constants.tint[0] = constants.tint[1] = constants.tint[2] = 1.0f;
            constants.tint[3] = kLayerGap * metre / place.span;
            constants.scale[0] = reach;
            constants.scale[1] = place.span;
            constants.scale[2] = record.draw.grass_height;
            constants.scale[3] = record.classed.rule == ClassRule::SoftEdges || material.alpha_test == AlphaTest::Always ? 0.5f : material.alpha_reference;
            constants.flags[0] = (draw_class == DrawClass::Cutout && textured ? kGroundCutout : 0u) | (record.draw.vertex_colors ? kGroundVertexColors : 0u) |
                                 (image.has_alpha && !material.ignore_texture_alpha ? 0u : kGroundNoTextureAlpha) | (material.black_is_clear ? kGroundBlackIsClear : 0u) |
                                 (over != nullptr ? kGroundPeel : 0u) | (path ? kGroundPath : 0u);
            const VkDescriptorImageInfo albedo = {pipelines_.SamplerFor(material), image.view, image.surface ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            const VkDescriptorImageInfo layer_above = {pipelines_.SamplerFor(Material{}), over != nullptr ? over->depth.layers[0] : shadow_stand_in_.layers[0],
                                                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            Material                    clamped;
            const VkDescriptorImageInfo path_ground = {pipelines_.SamplerFor(clamped), path ? Current(record.draw.path_map).view : Current(white_).view,
                                                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            const std::array<const VkDescriptorImageInfo *, 3> images = {&albedo, &layer_above, &path_ground};
            std::array<VkWriteDescriptorSet, 3>                 writes = {};
            for (std::uint32_t i = 0; i < writes.size(); i++) {
                writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                writes[i].dstBinding = i;
                writes[i].descriptorCount = 1;
                writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                writes[i].pImageInfo = images[i];
            }
            pipelines_.PushDescriptors()(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.GroundMapLayout(), 0, 3, writes.data());
            vkCmdPushConstants(commands, pipelines_.GroundMapLayout(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(constants), &constants);
            vkCmdBindVertexBuffers(commands, 0, 1, &ground.vertices, &ground.vertex_offset);
            vkCmdBindIndexBuffer(commands, ground.indices, ground.index_offset, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(commands, record.draw.index_count, 1, record.draw.first_index, 0, 0);
        }
        vkCmdEndRendering(commands);
        Barrier(commands, level.color.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        ShadowBarrier(commands, level.depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                      VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        level.place = place;
        level.valid = true;
    }

    // Where the grass is pressed aside (trail.comp), once a tick: round the player (or the camera), on texels of the world, moved from the tick
    // before's and eased back, the tick's pushes stamped in. The tick before's is kept beside it, for where the grass stood the frame before.
    void RunTrail(const Tick &tick) {
        const bool drawn = std::ranges::any_of(tick.meshes, [](const Tick::MeshRecord &record) { return record.grass; });
        if (!drawn || tick.serial == trail_serial_) {
            return;
        }
        Mat4 world_from_eye{};
        if (!tick.sun || tick.sun->view >= tick.views.size() || !Invert(tick.views[tick.sun->view], &world_from_eye)) {
            return;
        }
        const float metre = host_.world_units_per_metre > 0.0f ? host_.world_units_per_metre : 1.0f;
        const float texel = 2.0f * kTrailReach * metre / static_cast<float>(kTrailSize);
        const float centre_x = tick.player ? tick.player->x : world_from_eye[12];
        const float centre_z = tick.player ? tick.player->z : world_from_eye[14];
        const float x = std::floor(centre_x / texel) * texel;
        const float z = std::floor(centre_z / texel) * texel;
        PauseRendering();
        Frame                &frame = frames_[frame_index_];
        const VkCommandBuffer commands = frame.commands;
        if (trail_[0].image == VK_NULL_HANDLE) {
            for (Image &map : trail_) {
                map = gpu_.MakeImage(kTrailSize, kTrailSize, 1, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_FORMAT_R16G16B16A16_SFLOAT);
                Barrier(commands, map.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                        VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            }
            trail_valid_ = false;
        }
        if (frame.trail_pushes.buffer == VK_NULL_HANDLE) {
            frame.trail_pushes = gpu_.MakeBuffer(sizeof(TrailHead) + kMostPushes * 32, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, Gpu::Placement::Staging);
        }
        const double rate = host_.tick_rate > 0.0 ? host_.tick_rate : 60.0;
        const float  seconds = static_cast<float>(static_cast<double>(tick.serial - trail_serial_) / rate);
        const float  moved_x = std::round((x - trail_place_[0]) / texel);
        const float  moved_z = std::round((z - trail_place_[1]) / texel);
        const bool   afresh = !trail_valid_ || tick.cut || tick.camera_cut || std::abs(moved_x) >= kTrailSize || std::abs(moved_z) >= kTrailSize || seconds > 1.0f;
        TrailHead head = {};
        head.place[0] = x;
        head.place[1] = z;
        head.place[2] = kTrailReach * metre;
        head.place[3] = texel;
        head.moved[0] = moved_x;
        head.moved[1] = moved_z;
        head.moved[2] = std::exp(-std::max(seconds, 0.0f) / kTrailEase);
        head.moved[3] = afresh ? 1.0f : 0.0f;
        const GroundLevel &ground = ground_[0];
        head.ground[0] = ground.place.x;
        head.ground[1] = ground.place.z;
        head.ground[2] = ground.place.reach;
        head.ground[3] = ground.valid ? 1.0f : 0.0f;
        head.heights[0] = ground.place.top;
        head.heights[1] = ground.place.span;
        head.heights[2] = metre;
        head.heights[3] = kGrassReachUp * metre;
        head.counts[0] = static_cast<std::uint32_t>(std::min(tick.pushes.size(), kMostPushes));
        auto *bytes = static_cast<std::uint8_t *>(frame.trail_pushes.mapped);
        std::memcpy(bytes, &head, sizeof(head));
        for (std::uint32_t i = 0; i < head.counts[0]; i++) {
            const Push &push = tick.pushes[i];
            const float two[8] = {push.from.x, push.from.y, push.from.z, push.radius, push.to.x, push.to.y, push.to.z, std::clamp(push.strength, 0.0f, 1.0f)};
            std::memcpy(bytes + sizeof(head) + i * sizeof(two), two, sizeof(two));
        }
        const std::uint32_t earlier = trail_now_;
        const std::uint32_t later = trail_now_ ^ 1u;
        Material nearest;
        nearest.filter = Filter::Nearest;
        const VkDescriptorImageInfo before = {pipelines_.SamplerFor(nearest), trail_[earlier].view, VK_IMAGE_LAYOUT_GENERAL};
        const VkDescriptorImageInfo now = {VK_NULL_HANDLE, trail_[later].view, VK_IMAGE_LAYOUT_GENERAL};
        const VkDescriptorImageInfo depth = {pipelines_.SamplerFor(nearest), ground.depth.image != VK_NULL_HANDLE ? ground.depth.layers[0] : shadow_stand_in_.layers[0],
                                             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorBufferInfo pushes = {frame.trail_pushes.buffer, 0, VK_WHOLE_SIZE};
        std::array<VkWriteDescriptorSet, 4> writes = {};
        for (std::uint32_t i = 0; i < writes.size(); i++) {
            writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[i].dstBinding = i;
            writes[i].descriptorCount = 1;
        }
        writes[0].descriptorType = writes[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[0].pImageInfo = &before;
        writes[2].pImageInfo = &depth;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[1].pImageInfo = &now;
        writes[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[3].pBufferInfo = &pushes;
        // The grass read both last frame: done with them before one is written.
        VkMemoryBarrier2 barrier = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
        VkDependencyInfo dependency = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dependency.memoryBarrierCount = 1;
        dependency.pMemoryBarriers = &barrier;
        vkCmdPipelineBarrier2(commands, &dependency);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_.Trail());
        pipelines_.PushDescriptors()(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_.TrailLayout(), 0, static_cast<std::uint32_t>(writes.size()), writes.data());
        vkCmdDispatch(commands, kTrailSize / 8, kTrailSize / 8, 1);
        barrier.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT;
        vkCmdPipelineBarrier2(commands, &dependency);
        trail_before_place_ = trail_place_;
        trail_place_ = {x, z};
        trail_before_valid_ = trail_valid_ && !afresh;
        trail_valid_ = true;
        trail_serial_ = tick.serial;
        trail_now_ = later;
    }

    // Each frame, the blades round the camera from each level of the ground map (grass.comp), into the grass's mesh and its indirect draw; none
    // where there's no map, or the tick draws no grass. The wind bends them, at this frame's time and the frame before's.
    void RunGrass(const Tick &tick) {
        const bool drawn = std::ranges::any_of(tick.meshes, [](const Tick::MeshRecord &record) { return record.grass; });
        if (!drawn || grass_mesh_ == MeshId::None) {
            return;
        }
        PauseRendering();
        Frame                &frame = frames_[frame_index_];
        const VkCommandBuffer commands = frame.commands;
        const auto            memory = [&](VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access, VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access) {
            VkMemoryBarrier2 barrier = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
            barrier.srcStageMask = src_stage;
            barrier.srcAccessMask = src_access;
            barrier.dstStageMask = dst_stage;
            barrier.dstAccessMask = dst_access;
            VkDependencyInfo dependency = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
            dependency.memoryBarrierCount = 1;
            dependency.pMemoryBarriers = &barrier;
            vkCmdPipelineBarrier2(commands, &dependency);
        };
        // The frames before have drawn from the meshes (the cards' streams, the thin blades' records in the vertex shader) and DC_GRASS_TRACE
        // copied their counts: done with them before they're written again.
        memory(VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT |
                   VK_PIPELINE_STAGE_2_TRANSFER_BIT,
               0,
               VK_PIPELINE_STAGE_2_TRANSFER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
        const VkDrawIndexedIndirectCommand none = {0, 1, 0, 0, 0};
        vkCmdUpdateBuffer(commands, grass_draw_.buffer, 0, sizeof(none), &none);
        vkCmdUpdateBuffer(commands, grass_blades_draw_.buffer, 0, sizeof(none), &none);
        Mat4 world_from_eye{};
        if (!tick.sun || tick.sun->view >= tick.views.size() || !Invert(tick.views[tick.sun->view], &world_from_eye) ||
            std::ranges::none_of(ground_, [](const GroundLevel &level) { return level.valid; })) {
            memory(VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT, VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT);
            return;
        }
        memory(VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
               VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
        if (frame.grass_levels.buffer == VK_NULL_HANDLE) {
            frame.grass_levels = gpu_.MakeBuffer(kGrassLevelBytes * ground_.size(), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, Gpu::Placement::Staging);
        }
        // The wind's time: the tick's, at the frame's moment between it and the one before (held, the tick's own).
        const double rate = host_.tick_rate > 0.0 ? host_.tick_rate : 60.0;
        const double now = tick.wind_time - (moment_ != nullptr && !tick.wind_held ? 1.0 - moment_->at : 0.0) / rate;
        const float  across = std::sqrt(tick.wind.toward.x * tick.wind.toward.x + tick.wind.toward.z * tick.wind.toward.z);
        const float  speed = across > 1e-6f ? std::max(tick.wind.speed, 0.0f) : 0.0f;
        if (!(grass_time_before_ <= now) || now - grass_time_before_ > 0.5) {
            grass_time_before_ = now; // a jump: as if still the frame before
            grass_wind_before_ = speed;
        }
        const Mat4  view_clip = Multiply(tick.sun->projection, tick.views[tick.sun->view]);
        const bool  sheltered = shelter_map_.image != VK_NULL_HANDLE && shelter_serial_ != 0;
        Material    nearest;
        nearest.filter = Filter::Nearest;
        const VkSampler sampler = pipelines_.SamplerFor(nearest);
        Material    smooth;
        const VkSampler linear = pipelines_.SamplerFor(smooth);
        const Mesh &mesh = meshes_.at(grass_mesh_);
        const Mesh &thin = meshes_.at(grass_blades_mesh_);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_.Grass());
        for (std::size_t which = 0; which < ground_.size(); which++) {
            const GroundLevel &level = ground_[which];
            if (!level.valid) {
                continue;
            }
            const ShelterPlace &place = level.place;
            GrassLevel          constants = {};
            std::memcpy(constants.view_clip, view_clip.data(), sizeof(constants.view_clip));
            constants.eye[0] = world_from_eye[12];
            constants.eye[1] = world_from_eye[13];
            constants.eye[2] = world_from_eye[14];
            constants.map[0] = place.x;
            constants.map[1] = place.z;
            constants.map[2] = place.reach;
            constants.map[3] = 2.0f * place.reach / static_cast<float>(level.size);
            constants.heights[0] = place.top;
            constants.heights[1] = place.span;
            constants.heights[2] = place.metre;
            constants.heights[3] = kGrassWhole * place.metre;
            constants.range[0] = level.from * place.metre;
            constants.range[1] = level.to * place.metre;
            // Only the far level sinks, at its edge; the near hands over to it at full height.
            constants.range[2] = (!level.blades ? 0.85f * level.to : 2.0f * level.to) * place.metre;
            constants.range[3] = level.per_texel;
            constants.wind[0] = across > 1e-6f ? tick.wind.toward.x / across : 1.0f;
            constants.wind[1] = across > 1e-6f ? tick.wind.toward.z / across : 0.0f;
            constants.wind[2] = speed;
            constants.wind[3] = grass_wind_before_;
            // Wrapped once a day of play, where a float still holds a sixtieth of a second: the gusts jump once then, for a frame.
            constants.times[0] = static_cast<float>(std::fmod(now, 86400.0));
            constants.times[1] = static_cast<float>(std::fmod(now, 86400.0) - (now - grass_time_before_));
            constants.times[2] = shelter_drawn_.top;
            constants.times[3] = shelter_drawn_.span;
            constants.shelter[0] = shelter_drawn_.x;
            constants.shelter[1] = shelter_drawn_.z;
            constants.shelter[2] = shelter_drawn_.reach;
            constants.shelter[3] = sheltered ? 1.0f : 0.0f;
            constants.counts[0] = level.blades ? kMostThinBlades : kMostBlades;
            constants.counts[1] = level.most_here;
            constants.counts[2] = level.blades ? 1u : 0u;
            if (tick.player) {
                constants.player[0] = tick.player->x;
                constants.player[1] = tick.player->y;
                constants.player[2] = tick.player->z;
                constants.player[3] = 1.0f;
            }
            // Near, medium and far: how far round the player the blades are all there, and how far the far level's cards reach.
            constexpr std::array<float, 3> kFull = {40.0f, kGrassFull, 80.0f};
            constexpr std::array<float, 3> kCardsReach = {120.0f, 250.0f, 250.0f};
            const int distance_setting = vegetation_distance_.load();
            constants.zones[0] = (tick.player ? kFull[static_cast<std::size_t>(distance_setting)] : kGrassCameraFull) * place.metre;
            if (&level == &ground_[1]) {
                const float reach = kCardsReach[static_cast<std::size_t>(distance_setting)];
                constants.range[1] = reach * place.metre;
                constants.range[2] = 0.85f * reach * place.metre;
            }
            constants.zones[1] = kGrassHandOver * place.metre;
            // A pixel's angle on the screen: a thin blade is never narrower than a pixel, which no edge smoothing can draw.
            const float down = tick.sun->projection[5];
            constants.zones[2] = down != 0.0f && target_height_ > 0 ? 2.0f / (std::abs(down) * static_cast<float>(target_height_)) : 0.0f;
            // The gusts: how strong (the wind's gustiness, a standard deviation of its mean), carried at the mean wind's speed, the field's size.
            constants.gusts[0] = 0.2f + 0.3f * std::clamp(tick.wind.gustiness, 0.0f, 1.0f);
            constants.gusts[1] = kGustCarry * std::max(speed, 0.05f) / 0.4f;
            constants.gusts[2] = static_cast<float>(kGustSize);
            const float trail_reach = kTrailReach * place.metre;
            constants.trail[0] = trail_place_[0];
            constants.trail[1] = trail_place_[1];
            constants.trail[2] = trail_reach;
            constants.trail[3] = trail_valid_ ? 1.0f : 0.0f;
            constants.trail_before[0] = trail_before_place_[0];
            constants.trail_before[1] = trail_before_place_[1];
            constants.trail_before[2] = trail_reach;
            constants.trail_before[3] = trail_before_valid_ ? 1.0f : 0.0f;
            std::memcpy(static_cast<std::uint8_t *>(frame.grass_levels.mapped) + which * kGrassLevelBytes, &constants, sizeof(constants));
            const VkDescriptorImageInfo color = {linear, level.color.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}; // read between texels at each clump
            const VkDescriptorImageInfo height = {sampler, level.depth.layers[0], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            const VkDescriptorImageInfo cover = {linear, sheltered ? shelter_map_.layers[0] : level.depth.layers[0], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            const std::array<VkDescriptorBufferInfo, 7> buffers = {{{mesh.vertices.buffer, 0, VK_WHOLE_SIZE},
                                                                    {mesh.previous.buffer, 0, VK_WHOLE_SIZE},
                                                                    {grass_draw_.buffer, 0, VK_WHOLE_SIZE},
                                                                    {frame.grass_levels.buffer, which * kGrassLevelBytes, sizeof(GrassLevel)},
                                                                    {thin.vertices.buffer, 0, VK_WHOLE_SIZE},
                                                                    {thin.vertices.buffer, 0, VK_WHOLE_SIZE}, // binding 8, which the blades' records leave unread
                                                                    {grass_blades_draw_.buffer, 0, VK_WHOLE_SIZE}}};
            Material gusty;
            gusty.wrap_u = gusty.wrap_v = Wrap::Repeat;
            const VkImageView           gust_view = Current(gust_field_).view;
            const VkDescriptorImageInfo gusts = {pipelines_.SamplerFor(gusty), gust_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            const bool                  trailed = trail_valid_ && trail_[0].image != VK_NULL_HANDLE;
            const VkImageView           trail_now = trailed ? trail_[trail_now_].view : gust_view;
            const VkImageView           trail_then = trailed ? trail_[trail_now_ ^ 1u].view : gust_view;
            const VkImageLayout         trail_layout = trailed ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            const VkDescriptorImageInfo pressed_now = {linear, trail_now, trail_layout};
            const VkDescriptorImageInfo pressed_before = {linear, trail_then, trail_layout};
            std::array<VkWriteDescriptorSet, 13> writes = {};
            for (std::uint32_t i = 0; i < writes.size(); i++) {
                writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                writes[i].dstBinding = i;
                writes[i].descriptorCount = 1;
            }
            writes[0].descriptorType = writes[1].descriptorType = writes[5].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[0].pImageInfo = &color;
            writes[1].pImageInfo = &height;
            writes[5].pImageInfo = &cover;
            for (std::uint32_t i = 2; i < 5; i++) {
                writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                writes[i].pBufferInfo = &buffers[i - 2];
            }
            writes[6].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            writes[6].pBufferInfo = &buffers[3];
            for (std::uint32_t i = 7; i < 10; i++) {
                writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                writes[i].pBufferInfo = &buffers[i - 3];
            }
            writes[10].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[10].pImageInfo = &gusts;
            writes[11].descriptorType = writes[12].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[11].pImageInfo = &pressed_now;
            writes[12].pImageInfo = &pressed_before;
            pipelines_.PushDescriptors()(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_.GrassLayout(), 0, static_cast<std::uint32_t>(writes.size()), writes.data());
            vkCmdDispatch(commands, (level.size + 7) / 8, (level.size + 7) / 8, 1);
        }
        grass_time_before_ = now;
        grass_wind_before_ = speed;
        // Made for the draws: the cards' streams, the thin blades' records (read by the vertex shader), the indirect counts and their trace's copy.
        memory(VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
               VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT |
                   VK_PIPELINE_STAGE_2_TRANSFER_BIT,
               VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT |
                   VK_ACCESS_2_TRANSFER_READ_BIT);
        static const bool tracing = [] {
            const char *value = std::getenv("DC_GRASS_TRACE");
            return value != nullptr && value[0] == '1';
        }();
        if (tracing) {
            if (frame.grass_count.buffer == VK_NULL_HANDLE) {
                frame.grass_count = gpu_.MakeBuffer(16, VK_BUFFER_USAGE_TRANSFER_DST_BIT, Gpu::Placement::Readback);
            }
            const VkBufferCopy copy = {0, 0, sizeof(std::uint32_t)};
            vkCmdCopyBuffer(commands, grass_draw_.buffer, frame.grass_count.buffer, 1, &copy);
            const VkBufferCopy thin_copy = {0, sizeof(std::uint32_t), sizeof(std::uint32_t)};
            vkCmdCopyBuffer(commands, grass_blades_draw_.buffer, frame.grass_count.buffer, 1, &thin_copy);
            CopiesDone(commands, VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
            frame.grass_counting = true;
        }
    }

    // DC_GRASS_TRACE=1: the most clumps a frame made, against how many the mesh holds, every 300 frames counted.
    void CollectGrassCount(Frame &frame) {
        if (!frame.grass_counting) {
            return;
        }
        frame.grass_counting = false;
        gpu_.Invalidate(frame.grass_count);
        const auto         *counts = static_cast<const std::uint32_t *>(frame.grass_count.mapped);
        grass_most_counted_ = std::max(grass_most_counted_, counts[0] / kBladeIndices);
        grass_most_thin_ = std::max(grass_most_thin_, counts[1] / kThinIndices);
        if (++grass_frames_counted_ >= 300) {
            std::fprintf(stderr, "grass: at most %u card clumps a frame of %u, %u thin blades of %u\n", grass_most_counted_, kMostBlades, grass_most_thin_,
                         kMostThinBlades);
            grass_most_counted_ = 0;
            grass_most_thin_ = 0;
            grass_frames_counted_ = 0;
        }
    }

    // Forgets the shelter map, and any drawn before now still on its way back: everywhere open until the next is drawn.
    void ForgetShelter() {
        shelter_serial_ = 0;
        shelter_forgotten_ = ++shelter_generation_;
        const std::scoped_lock known(shelter_lock_);
        shelter_heights_.clear();
    }

    // The shelter map a frame drew, once the GPU has finished it: each texel's depth as the height of the highest surface there, -infinity for none.
    // One drawn before the last forgetting, or older than the map kept, is dropped; a newer one is kept though a later drawing is on its way, so a
    // map drawn every tick still arrives.
    void CollectShelter(Frame &frame) {
        if (!frame.shelter_waiting) {
            return;
        }
        const ShelterPlace place = *frame.shelter_waiting;
        frame.shelter_waiting.reset();
        if (place.generation <= shelter_forgotten_ || place.generation <= shelter_kept_) {
            return;
        }
        shelter_kept_ = place.generation;
        gpu_.Invalidate(frame.shelter_read); // Readback memory is cached, and needn't be coherent
        const auto            *depths = static_cast<const float *>(frame.shelter_read.mapped);
        std::vector<float>     heights(static_cast<std::size_t>(kShelterSize) * kShelterSize);
        for (std::size_t texel = 0; texel < heights.size(); texel++) {
            heights[texel] = depths[texel] < 1.0f ? place.top - depths[texel] * place.span : -std::numeric_limits<float>::infinity();
        }
        const std::scoped_lock known(shelter_lock_);
        shelter_heights_ = std::move(heights);
        shelter_known_ = place;
    }

    // Ambient occlusion's camera: the lights' scene's, or in a frame without lights, the first lit solid mesh's on the screen, drawn in perspective, so
    // occlusion doesn't come and go with the lights.
    bool OcclusionCamera(const Tick::MeshRecord &record) {
        const DrawClass draw_class = record.classed.draw_class;
        const Mat4     &projection = record.projection;
        if (!record.draw.material.lit || record.interface_target || (draw_class != DrawClass::Opaque && draw_class != DrawClass::Cutout) ||
            projection[15] != 0.0f || projection[11] == 0.0f) {
            return false;
        }
        Mat4 inverse{};
        if (!Invert(projection, &inverse)) {
            return false;
        }
        occlusion_view_ = record.view;
        occlusion_projection_ = projection;
        occlusion_inverse_ = inverse;
        occluding_ = true;
        return true;
    }

    void PrepareObjects(const Tick &tick) {
        PrepareLights(tick);
        // The wind's time for swaying plants (SwayFor): the tick's, at the frame's moment between it and the one before, as the grass's.
        {
            const double rate = host_.tick_rate > 0.0 ? host_.tick_rate : 60.0;
            const double now = tick.wind_time - (moment_ != nullptr && !tick.wind_held ? 1.0 - moment_->at : 0.0) / rate;
            sway_time_before_ = sway_time_ <= now && now - sway_time_ <= 0.5 ? sway_time_ : now; // a jump: as if still the frame before
            sway_time_ = now;
        }
        occluding_ = false;
        if (occlusion_now_ && host_.linear && lights_on_) {
            occlusion_view_ = light_view_;
            occlusion_projection_ = light_projection_;
            occlusion_inverse_ = light_inverse_;
            occluding_ = true;
        }
        object_pixels_.resize(tick.meshes.size());
        mesh_character_.assign(tick.meshes.size(), 0);
        object_worlds_.resize(tick.meshes.size());
        // For water's reflection and the area's probe, which only a frame with water draws.
        const bool water = std::ranges::any_of(tick.meshes, [](const Tick::MeshRecord &record) { return record.draw.refracts; });
        object_copies_.resize(water ? std::min(tick.meshes.size(), kMostObjects) : 0);
        frame_clips_ = motion_ ? history_[history_now_].clips.data() : nullptr;
        frame_drawn_ = motion_ ? history_[history_now_].drawn.data() : nullptr;
        const Image *target = &target_;
        bool         camera_found = false;
        for (std::size_t index = 0; index < tick.commands.size(); index++) {
            const Tick::Command &command = tick.commands[index];
            if (const auto *draw_to = std::get_if<Tick::DrawTo>(&command)) {
                target = draw_to->target == TextureId::None ? &target_ : &textures_.at(draw_to->target);
            } else if (const auto *mesh = std::get_if<Tick::Mesh>(&command)) {
                // Never the sky's camera, which draws around the eye.
                if (!camera_found && !occluding_ && occlusion_now_ && host_.linear && target == &target_ && tick.passes[index] != Pass::Sky) {
                    camera_found = OcclusionCamera(tick.meshes[mesh->index]);
                }
                mesh_character_[mesh->index] = tick.passes[index] == Pass::Characters ? 1 : 0;
                object_pixels_[mesh->index] = {2.0f * target->scale_x / static_cast<float>(target->width) / 16.0f, 2.0f * target->scale_y / static_cast<float>(target->height) / 16.0f};
            }
        }
        const std::size_t count = std::min(tick.meshes.size(), kMostObjects);
        culled_.assign(tick.meshes.size(), 0);
        const auto        fill = [&](std::size_t index) { FillObject(tick, index); };
        if (count >= host_.parallel_from) {
            workers_.ForEach(count, fill);
        } else {
            for (std::size_t index = 0; index < count; index++) {
                fill(index);
            }
        }
    }

    // On a worker, so it only reads what the frame has already settled.
    void FillObject(const Tick &tick, std::size_t index) const {
        const Tick::MeshRecord &record = tick.meshes[index];
        const MeshDraw         &draw = record.draw;
        const Material         &material = draw.material;
        const std::int32_t      match = Moving() ? link_.meshes[index] : -1;
        Mat4                    transform = draw.transform;
        if (match >= 0 && before_->meshes[static_cast<std::size_t>(match)].draw.transform != transform) {
            const Mat4 &earlier = before_->meshes[static_cast<std::size_t>(match)].draw.transform;
            if (draw.rebuilt) {
                transform = InterpolatePlace(earlier, draw.transform, moment_->at); // what it was built from may not turn with the object, as light doesn't
            } else {
                Interpolate(earlier, draw.transform, moment_->at, &transform);
            }
        }
        ObjectConstants object = {};
        const Mat4      mvp = Multiply(Multiply(Multiply(Multiply(record.projection, views_[record.view]), draw.projection), transform), draw.local);
        std::memcpy(object.mvp, mvp.data(), sizeof(object.mvp));
        // A plant wholly off the screen goes undrawn there (the play loop's plays): its box grown by a share of its size for its sway and flutter, which
        // the vertex shader moves its leaves by. Its shadow is still cast (the sun's passes don't ask).
        if (index < culled_.size()) {
            Bounds box;
            box.low = record.plant_low;
            box.high = record.plant_high;
            const float size = box.Empty() ? 0.0f : std::max({box.high.x - box.low.x, box.high.y - box.low.y, box.high.z - box.low.z});
            culled_[index] = OutsideView(mvp, box, kPlantViewMargin * size) ? 1 : 0;
        }
        if (frame_clips_ != nullptr) {
            // Where the frame before drew it, or with nothing to say, where it would have stood still in the world.
            Mat4               previous = mvp;
            const History     &before = history_[history_now_ ^ 1];
            const std::int32_t earlier = Earlier(link_.meshes, index);
            if (earlier >= 0 && static_cast<std::size_t>(earlier) < before.drawn.size() && before.drawn[static_cast<std::size_t>(earlier)] != 0) {
                previous = before.clips[static_cast<std::size_t>(earlier)];
            } else if (follows_ != Follows::Nothing) {
                previous = Multiply(Multiply(Multiply(Multiply(record.projection, EarlierView(record.view)), draw.projection), transform), draw.local);
            }
            std::memcpy(object.previous_mvp, previous.data(), sizeof(object.previous_mvp));
            frame_clips_[index] = mvp;
            frame_drawn_[index] = 1;
        }
        for (std::size_t axis = 0; axis < 3; axis++) {
            // The object's axes at unit length: its normals turn with it, whatever its scale.
            const float *column = transform.data() + axis * 4;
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
        // Water is unlit, so its light slots carry its way between the screen and its eye's space instead (draw2d.frag with REFRACT): the projection it was
        // drawn with and its inverse, column by column, for its depth and reflections whatever lights the frame has.
        if (draw.refracts && !material.lit) {
            Mat4 unproject{};
            if (Invert(record.projection, &unproject)) {
                for (std::size_t column = 0; column < 4; column++) {
                    for (std::size_t row = 0; row < 4; row++) {
                        object.light_direction[column][row] = unproject[column * 4 + row];
                        object.light_color[column][row] = record.projection[column * 4 + row];
                    }
                }
            }
        }
        // The low byte the count; above it, which lights are the sun's (shadowed), for the shader's shadow.
        std::uint32_t shadowed = 0;
        for (int i = 0; i < std::min(lighting.light_count, kMaxDirectionalLights); i++) {
            shadowed |= lighting.lights[static_cast<std::size_t>(i)].shadowed ? 1u << i : 0u;
        }
        object.light_count = static_cast<std::uint32_t>(std::clamp(lighting.light_count, 0, kMaxDirectionalLights)) | shadowed << 8;
        object_worlds_[index] = Multiply(transform, draw.local);
        const auto put = [](float *to, const Color &color, float alpha) {
            to[0] = color.r;
            to[1] = color.g;
            to[2] = color.b;
            to[3] = alpha;
        };
        put(object.ambient, lighting.ambient, 1.0f);
        // Light in linear light, the same for the whole draw, worked out here once rather than for every pixel (LinearLight in draw2d.frag): the
        // ambient decoded, and each light the intensity that makes the ground it falls on (facing the scene's up), the ambient with it, as bright as
        // the game made it. The game added its light to its colours as they're encoded, where light adds as it is: matched on a surface facing the light
        // squarely, as at first, the ground it strikes at a slant came out brighter than the game's, its pale highlights near white in the morning
        // and at noon (the owner's look, 2026-11-17). Matched on the ground, a surface facing the light squarely is a little less bright than the game's
        // instead (a tenth under a low sun). Never matched at a lower slant than the lowest sun's (kLeastStrike), on either side of level, so a light
        // turning past level doesn't jump; where the scene has no up, matched squarely. Only what can be lit in linear light needs it; and as most of a
        // scene's draws share their light, each worker keeps its last answer.
        if (material.lit && host_.linear) {
            const std::size_t lights = std::min<std::size_t>(lighting.light_count, kMaxDirectionalLights);
            // The ambient (with its tint), the material's tint, each light's colour, then how squarely each strikes the ground; the rest zero.
            std::array<float, 6 + 4 * kMaxDirectionalLights> in = {lighting.ambient.r * draw.ambient_tint.r, lighting.ambient.g * draw.ambient_tint.g,
                                                                   lighting.ambient.b * draw.ambient_tint.b, material.tint.r, material.tint.g, material.tint.b};
            constexpr std::size_t kStrikes = 6 + 3 * kMaxDirectionalLights;
            const Vec3           &up = record.scene_light.up;
            const float           up_square = up.x * up.x + up.y * up.y + up.z * up.z; // as Hemisphere asks, in draw2d.frag
            for (std::size_t i = 0; i < lights; i++) {
                std::copy_n(object.light_color[i], 3, in.begin() + static_cast<std::ptrdiff_t>(6 + i * 3));
                const Vec3 &way = lighting.lights[i].direction;
                const float way_length = std::sqrt(way.x * way.x + way.y * way.y + way.z * way.z);
                const bool  slants = up_square >= 0.5f && way_length > 1e-6f;
                const float strikes = slants ? -(up.x * way.x + up.y * way.y + up.z * way.z) / (std::sqrt(up_square) * way_length) : 1.0f;
                in[kStrikes + i] = slants ? std::max(strikes, kLeastStrike) : 1.0f;
            }
            struct LinearLightOf {
                bool                  valid = false;
                decltype(in)          in = {};
                float                 ambient[4] = {};
                float                 light[kMaxDirectionalLights][4] = {};
            };
            thread_local LinearLightOf last;
            if (!last.valid || last.in != in) {
                const auto decode = [](float encoded) {
                    const float c = std::max(encoded, 0.0f);
                    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
                };
                last = {.valid = true, .in = in};
                for (std::size_t channel = 0; channel < 3; channel++) {
                    last.ambient[channel] = decode(in[channel]);
                    for (std::size_t i = 0; i < lights; i++) {
                        const float strikes = in[kStrikes + i];
                        last.light[i][channel] =
                            (decode(in[channel] + in[6 + i * 3 + channel] * in[3 + channel] * strikes) - last.ambient[channel]) / strikes;
                    }
                }
            }
            std::memcpy(object.linear_ambient, last.ambient, sizeof(object.linear_ambient));
            std::memcpy(object.linear_light, last.light, sizeof(object.linear_light));
        }
        object.hemisphere[0] = record.scene_light.up.x;
        object.hemisphere[1] = record.scene_light.up.y;
        object.hemisphere[2] = record.scene_light.up.z;
        object.hemisphere[3] = record.scene_light.ground;
        put(object.tint, material.tint, draw.opacity);
        put(object.ambient_tint, draw.ambient_tint, 1.0f);
        object.fog[0] = lighting.fog.offset;
        object.fog[1] = lighting.fog.scale;
        object.fog[2] = lighting.fog.minimum;
        object.fog[3] = lighting.fog.maximum;
        std::copy(draw.world_u.begin(), draw.world_u.end(), object.world_u);
        std::copy(draw.world_v.begin(), draw.world_v.end(), object.world_v);
        const bool patterned = draw.refracts && !material.lit && draw.water_pattern != TextureId::None && draw.uv_source == UvSource::Mesh;
        const bool water = (draw.refracts && !material.lit && draw.uv_source == UvSource::Screen) || patterned; // its world_u and world_v are taken for its own
        if (water) {
            // Water's waves move with the ticks, as the heat's air does, so a capture draws the same waves each run and a frame between ticks carries them on.
            const double ticks = static_cast<double>(tick.serial) + (moment_ != nullptr ? static_cast<double>(std::min(moment_->at, 1.0f)) - 1.0 : 0.0);
            object.world_u[0] = static_cast<float>(std::fmod(ticks / std::max(host_.tick_rate, 1.0), 3600.0));
            // Its place in the world, in metres, for its waves: the object's axes at their own length and its origin, over the units in a metre.
            const Mat4  world = Multiply(transform, draw.local);
            const float metre = host_.world_units_per_metre > 0.0f && std::isfinite(host_.world_units_per_metre) ? 1.0f / host_.world_units_per_metre : 1.0f;
            for (std::size_t axis = 0; axis < 3; axis++) {
                for (std::size_t row = 0; row < 3; row++) {
                    object.normal_axes[axis][row] = world[axis * 4 + row] * metre;
                }
                object.world_u[axis + 1] = world[12 + axis] * metre;
            }
            // The frame on the target, which is all the sky the water reads from (letterboxed, the bars aren't): water is drawn from the screen
            // only on the scene's own target.
            PixelRect frame = {0, 0, static_cast<std::int32_t>(target_width_), static_cast<std::int32_t>(target_height_)};
            if (fit_ == FrameFit::Letterbox) {
                frame = Both(frame, PlaceClip(target_, {0.0f, 0.0f, frame_.width, frame_.height}));
            }
            const float across = static_cast<float>(std::max(target_width_, 1u));
            const float down = static_cast<float>(std::max(target_height_, 1u));
            object.world_v[0] = static_cast<float>(frame.left) / across;
            object.world_v[1] = static_cast<float>(frame.top) / down;
            object.world_v[2] = static_cast<float>(frame.right) / across;
            object.world_v[3] = static_cast<float>(frame.bottom) / down;
            // The eye's turn in the world, for the generic environment's directions: its unused linear light's slots, as an unlit draw has them.
            Mat4 eye_to_world{};
            if (Invert(views_[record.view], &eye_to_world)) {
                for (std::size_t axis = 0; axis < 3; axis++) {
                    const float *column = eye_to_world.data() + axis * 4;
                    const float  length = std::sqrt(column[0] * column[0] + column[1] * column[1] + column[2] * column[2]);
                    for (std::size_t row = 0; row < 3; row++) {
                        object.linear_light[axis][row] = length > 0.0f ? column[row] / length : 0.0f;
                    }
                }
            }
        }
        object.pixel[0] = object_pixels_[index][0];
        object.pixel[1] = object_pixels_[index][1];
        // In the scene the lights light: a lit mesh, for its light, and water, which reads the scene's depth by the same camera.
        const bool in_scene = lights_on_ && (material.lit || draw.refracts) && record.view == light_view_ && record.projection == light_projection_;
        object.flags = (material.lit ? kObjectLit : 0u) | (draw.vertex_colors ? kObjectVertexColors : 0u) | (material.fogged ? kObjectFogged : 0u) |
                       (material.albedo != TextureId::None || draw.refracts ? kObjectTextured : 0u) | (draw.uv_source == UvSource::Screen ? kObjectScreenUv : 0u) |
                       (draw.uv_source == UvSource::World ? kObjectWorldUv : 0u) |
                       (in_scene ? kObjectInScene : 0u) | (in_scene && material.lit && draw.point_lit ? kObjectPointLights : 0u) | (water ? kObjectWater : 0u) |
                       (in_scene && material.lit && mesh_character_[index] == 0 ? kObjectContact : 0u) | (patterned ? kObjectWaterPattern : 0u) |
                       (Detailed(draw) ? kObjectDetail : 0u) | (Occluded(draw) ? kObjectDetailOcclusion : 0u) |
                       (material.lit && draw.vertex_occlusion && occlusion_now_ ? kObjectVertexOcclusion : 0u) |
                       (material.lit && draw.foliage ? kObjectFoliage : 0u) | (material.lit && draw.foliage && draw.volume ? kObjectVolume : 0u) |
                       (in_scene && material.lit && draw.specular > 0.0f ? kObjectSpecular : 0u) |
                       (in_scene && material.lit && draw.specular > 0.0f && draw.roughness_map && Occluded(draw) ? kObjectRoughnessMap : 0u) |
                       (Pathed(draw) ? kObjectPath : 0u) | (draw.edge_noise != 0.0f ? kObjectEdgeNoise : 0u) |
                       (draw.edge_noise < 0.0f ? kObjectEdgeNoiseLow : 0u) |
                       // Lit or not (the towns' baked ground is unlit), its place in the eye's space through the scene's projection, for its depth.
                       (Pathed(draw) && lights_on_ && record.view == light_view_ && record.projection == light_projection_ ? kObjectPathDepth : 0u) |
                       (occluding_ && material.lit && record.view == occlusion_view_ && record.projection == occlusion_projection_
                            ? kObjectOccluded
                            : 0u);
        object.detail[0] = draw.detail_strength;
        object.detail[1] = draw.detail_tiles;
        object.detail[2] = Pathed(draw) ? kPathDepth * (host_.world_units_per_metre > 0.0f ? host_.world_units_per_metre : 1.0f) : 0.0f;
        object.detail[3] = Pathed(draw) ? kPathReach * (host_.world_units_per_metre > 0.0f ? host_.world_units_per_metre : 1.0f) : 0.0f;
        object.surface[0] = draw.specular;
        object.surface[1] = std::clamp(draw.roughness, 0.0f, 1.0f);
        object.surface[2] = std::max(draw.lift, 0.0f);
        if (const std::optional<SwayNow> sway = SwayFor(tick, draw, transform)) {
            object.flags |= kObjectSway | (draw.sway.leaves ? kObjectSwayLeaves : 0u) | (draw.sway.strand_cells > 0 ? kObjectSwayStrands : 0u);
            object.sway_now[0] = sway->bend_now.x;
            object.sway_now[1] = sway->bend_now.y;
            object.sway_now[2] = sway->bend_now.z;
            object.sway_now[3] = draw.sway.strand_cells > 0 ? static_cast<float>(draw.sway.strand_cells) : draw.sway.base.y;
            object.sway_before[0] = sway->bend_before.x;
            object.sway_before[1] = sway->bend_before.y;
            object.sway_before[2] = sway->bend_before.z;
            object.sway_before[3] = draw.sway.height;
            object.sway_more[0] = sway->time_now;
            object.sway_more[1] = sway->time_before;
            object.sway_more[2] = sway->flutter_now;
            object.sway_more[3] = sway->flutter_before;
        }
        std::memcpy(static_cast<std::uint8_t *>(Objects().mapped) + index * kObjectStride, &object, sizeof(object));
        if (index < object_copies_.size()) {
            object_copies_[index] = object; // for water's reflection, which mustn't read back from memory the GPU sees
        }
    }

    // A swaying plant's bend (MeshDraw::sway), now and the frame before, in its object: how far its top goes along the wind, the share of its
    // height Sway::bend at the strongest, by the scene's wind and its gusts where its base stands (as the grass takes them, at the same times),
    // and its flutter. Nothing unless it sways; nothing moves it in still air.
    struct SwayNow {
        Vec3  bend_now{};
        Vec3  bend_before{};
        float flutter_now = 0.0f;
        float flutter_before = 0.0f;
        float time_now = 0.0f;
        float time_before = 0.0f;
    };
    std::optional<SwayNow> SwayFor(const Tick &tick, const MeshDraw &draw, const Mat4 &transform) const {
        if (!draw.sway.on || !(draw.sway.height > 0.0f) || gust_pixels_.empty()) {
            return std::nullopt;
        }
        const float across = std::sqrt(tick.wind.toward.x * tick.wind.toward.x + tick.wind.toward.z * tick.wind.toward.z);
        const float speed = across > 1e-6f ? std::max(tick.wind.speed, 0.0f) : 0.0f;
        const Mat4  m = Multiply(transform, draw.local);
        const float height = draw.sway.height * std::sqrt(m[4] * m[4] + m[5] * m[5] + m[6] * m[6]); // in the world
        const Vec3  base = {m[0] * draw.sway.base.x + m[4] * draw.sway.base.y + m[8] * draw.sway.base.z + m[12],
                            m[1] * draw.sway.base.x + m[5] * draw.sway.base.y + m[9] * draw.sway.base.z + m[13],
                            m[2] * draw.sway.base.x + m[6] * draw.sway.base.y + m[10] * draw.sway.base.z + m[14]};
        const float metre = host_.world_units_per_metre > 0.0f && std::isfinite(host_.world_units_per_metre) ? host_.world_units_per_metre : 1.0f;
        // The object's axes inverted, to take a way in the world into the object.
        const float a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], i = m[10];
        const float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
        if (!(std::abs(det) > 1e-20f) || !std::isfinite(height)) {
            return std::nullopt;
        }
        const auto into_object = [&](float x, float y, float z) {
            return Vec3{((e * i - f * h) * x + (c * h - b * i) * y + (b * f - c * e) * z) / det, ((f * g - d * i) * x + (a * i - c * g) * y + (c * d - a * f) * z) / det,
                        ((d * h - e * g) * x + (b * g - a * h) * y + (a * e - b * d) * z) / det};
        };
        const auto at = [&](double time, Vec3 &bend, float &flutter) {
            const float strength = speed > 0.0f ? std::clamp(speed * 0.9f * GustShare(gust_pixels_, base, tick.wind, time, metre), 0.0f, 0.6f) : 0.0f;
            const float reach = height * draw.sway.bend * strength;
            bend = into_object(tick.wind.toward.x / std::max(across, 1e-6f) * reach, 0.0f, tick.wind.toward.z / std::max(across, 1e-6f) * reach);
            flutter = speed > 0.0f ? draw.sway.height * draw.sway.flutter * (0.3f + strength) : 0.0f;
        };
        SwayNow sway;
        at(sway_time_, sway.bend_now, sway.flutter_now);
        at(sway_time_before_, sway.bend_before, sway.flutter_before);
        // Wrapped once a day of play, as the grass's.
        sway.time_now = static_cast<float>(std::fmod(sway_time_, 86400.0));
        sway.time_before = static_cast<float>(std::fmod(sway_time_, 86400.0) - (sway_time_ - sway_time_before_));
        return sway;
    }

    // A lit mesh with a normal map that's there.
    bool Detailed(const MeshDraw &draw) const { return draw.material.lit && draw.detail_normal != TextureId::None && textures_.contains(draw.detail_normal); }
    // And one with an occlusion map.
    bool Occluded(const MeshDraw &draw) const { return draw.material.lit && draw.detail_occlusion != TextureId::None && textures_.contains(draw.detail_occlusion); }

    // The last write to a range, if a frame between ticks may have left anything else there.
    bool NeedsRestoring(std::size_t update) const { return rewrites_.last[update] != 0 && (link_.poses[update] >= 0 || rewrites_.repeated[update] != 0); }

    // Putting a pose back can't be the thing that doesn't fit, or the mesh would keep a pose between ticks for good.
    VkDeviceSize RestoringBytes(const Tick &tick) const {
        VkDeviceSize bytes = 0;
        for (std::size_t i = 0; Moving() && i < tick.mesh_updates.size(); i++) {
            if (NeedsRestoring(i)) {
                const Tick::MeshUpdateRecord &update = tick.mesh_updates[i];
                bytes += update.Posed() ? update.joint_count * sizeof(GpuJoint) + kStorageAlignment : (update.vertex_count * sizeof(GpuVertex3D) + 15) & ~VkDeviceSize{15};
            }
        }
        return bytes;
    }

    // Where each camera stands for this frame, and what carries a sprite from where its tick saw it to there.
    void PrepareViews(const Tick &tick) {
        views_ = tick.views;
        carries_.assign(tick.scenes.size(), std::nullopt);
        if (!Moving()) {
            if (motion_) {
                history_[history_now_].views = views_;
                PrepareEarlierCarries(tick);
            }
            return;
        }
        std::vector<bool> moved(tick.views.size(), false);
        for (std::size_t i = 0; i < tick.views.size(); i++) {
            const std::int32_t earlier = link_.views[i];
            if (earlier >= 0 && before_->views[static_cast<std::size_t>(earlier)] != tick.views[i]) {
                moved[i] = InterpolateView(before_->views[static_cast<std::size_t>(earlier)], tick.views[i], moment_->at, &views_[i]);
            }
        }
        for (std::size_t i = 0; i < tick.scenes.size(); i++) {
            const Tick::SpriteScene &scene = tick.scenes[i];
            Mat4                     unproject;
            Mat4                     place;
            if (moved[scene.view] && Invert(scene.projection, &unproject) && Invert(tick.views[scene.view], &place)) {
                carries_[i] = Multiply(Multiply(scene.projection, views_[scene.view]), Multiply(place, unproject));
            }
        }
        if (motion_) {
            history_[history_now_].views = views_;
            PrepareEarlierCarries(tick);
        }
    }

    // What carries a sprite from where its tick saw it to where the frame before's camera stood, as if it stood still in the world, as a mesh with no
    // earlier place does. None where that camera stood as the tick's does: the sprite's own vertices say where it was.
    void PrepareEarlierCarries(const Tick &tick) {
        earlier_carries_.assign(tick.scenes.size(), std::nullopt);
        if (follows_ == Follows::Nothing) {
            return;
        }
        for (std::size_t i = 0; i < tick.scenes.size(); i++) {
            const Tick::SpriteScene &scene = tick.scenes[i];
            const Mat4              &earlier = EarlierView(scene.view);
            Mat4                     unproject;
            Mat4                     place;
            if (earlier != tick.views[scene.view] && Invert(scene.projection, &unproject) && Invert(tick.views[scene.view], &place)) {
                earlier_carries_[i] = Multiply(Multiply(scene.projection, earlier), Multiply(place, unproject));
            }
        }
    }

    // A texture or surface as this frame sees it.
    const Image &Current(TextureId id) const {
        // What the tick saw when it was played, which feedback effects build on: moved aside by the tick's own finish, or by its lean first playing
        // for the frames that stand for it (its screen played after it, too).
        if (id == last_frame_ && (moment_ != nullptr || picture_swapped_for_ == playing_serial_)) {
            return older_frame_;
        }
        if (moment_ != nullptr) {
            const auto twin = twins_.find(id);
            if (twin != twins_.end() && twin->second.active) {
                return twin->second.image;
            }
        }
        return textures_.at(id);
    }

    // Being drawn to this frame says nothing of this: a flame's glow is put together in a surface from plain textures, and moves with the camera like anything else.
    bool OfScreen(TextureId id) const {
        const auto twin = twins_.find(id);
        return twin != twins_.end() && twin->second.active && twin->second.of_screen;
    }

    void NoteOfScreen(TextureId id, bool of_screen) {
        if (const auto twin = twins_.find(id); twin != twins_.end()) {
            twin->second.of_screen = of_screen;
        }
    }

    bool TwinActive(TextureId id) const {
        const auto twin = twins_.find(id);
        return twin != twins_.end() && twin->second.active;
    }

    void ActivateTwin(TextureId id, bool keep_contents) {
        const Image &image = textures_.at(id);
        auto         twin = twins_.find(id);
        if (twin == twins_.end()) {
            twin = twins_.emplace(id, Twin{MakeSurfaceImage(image, image.has_alpha, image.depth != VK_NULL_HANDLE || image.depth_deferred, image.depth_deferred)}).first;
            Recording([&](VkCommandBuffer commands) { ClearNewSurface(commands, twin->second.image); }); // in the frame being drawn, not waiting on the queue
        } else if (image.depth != VK_NULL_HANDLE && twin->second.image.depth_deferred) {
            // Its surface has needed depth since the stand-in was made.
            Image &made = twin->second.image;
            gpu_.MakeDepth(made.width, made.height, &made.depth, &made.depth_allocation, &made.depth_view);
            made.depth_deferred = false;
            Recording([&](VkCommandBuffer commands) { ClearNewDepth(commands, made); });
        }
        twin->second.made_in = playing_serial_;
        if (!twin->second.active) {
            twin->second.active = true;
            if (keep_contents) {
                // In texels: a texture at more detail than its logical size carries its rectangles to its pixels, as a surface does.
                const TexelRect all = {0, 0, image.logical_width, image.logical_height};
                Copy(image, all, twin->second.image, all, VK_FILTER_NEAREST);
            }
        }
    }

    void Run(const Tick &, const Tick::DrawTo &step) {
        PauseRendering();
        drawing_interface_ = false; // what it holds waits for the screen
        if (moment_ != nullptr && step.target != TextureId::None) {
            ActivateTwin(step.target, true);
        }
        drawing_to_ = step.target;
    }

    void Run(const Tick &, const Tick::Clear &step) {
        if (drawing_to_ == TextureId::None && step.interface_depth) {
            // The depth part is the interface's; a colour part still clears the screen, after what the interface has drawn so far is laid on it.
            if (step.clear_color) {
                Tick::Clear colour = step;
                colour.clear_depth = false;
                FlushFlames(); // cleared over, as when each was drawn at once
                LayInterface();
                ClearHere(colour);
            }
            EnsureInterfaceDepth();
            UseInterface();
            Tick::Clear depth = step;
            depth.clear_color = false;
            depth.interface_depth = false;
            ClearHere(depth);
            return;
        }
        if (drawing_to_ == TextureId::None) {
            if (step.clear_color || step.clear_depth) {
                FlushFlames(); // cleared over, or the depth that hid them gone, as when each was drawn at once
            }
            SplitForPass();
            LayInterface();
            ScreenDepth(false);
        }
        ClearHere(step);
    }

    // Clears what's being drawn to, or that part of it.
    void ClearHere(const Tick::Clear &step) {
        Frame &frame = frames_[frame_index_];
        if (step.clear_color) {
            BeforeWrite(!step.area);
        }
        EnsureRendering();
        std::array<VkClearAttachment, 4> attachments = {};
        std::uint32_t                    count = 0;
        if (step.clear_color) {
            const Color color = DrawingLinear() ? Decode(step.color) : step.color;
            attachments[count].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            attachments[count].clearValue.color = {{color.r, color.g, color.b, Drawing().has_alpha ? color.a : 1.0f}};
            count++;
            // What was there goes, and its motion with it: a cleared colour stands still.
            for (std::uint32_t attachment = 1; MotionHere() && attachment < 3; attachment++) {
                attachments[count].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                attachments[count].colorAttachment = attachment;
                attachments[count].clearValue.color = {{0.0f, 0.0f, 0.0f, 0.0f}};
                count++;
            }
        }
        if (step.clear_depth && rendering_depth_) {
            attachments[count].aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
            attachments[count].clearValue.depthStencil = {step.depth, 0};
            count++;
        }
        const Image &drawing = Drawing();
        PixelRect    pixels = step.area ? PlaceClip(drawing, *step.area) : PixelRect{0, 0, static_cast<std::int32_t>(drawing.width), static_cast<std::int32_t>(drawing.height)};
        if (LetterboxedHere()) {
            pixels = Both(pixels, FramePixels());
        }
        if (step.clear_color) {
            NoteWritten();
        }
        if (count != 0 && pixels.right > pixels.left && pixels.bottom > pixels.top) {
            scene_depth_touched_ = scene_depth_touched_ || (step.clear_depth && rendering_scene_depth_);
            VkClearRect rect = {{{pixels.left, pixels.top}, {static_cast<std::uint32_t>(pixels.right - pixels.left), static_cast<std::uint32_t>(pixels.bottom - pixels.top)}}, 0, 1};
            vkCmdClearAttachments(frame.commands, count, attachments.data(), 1, &rect);
        }
    }

    // The deviation of focus_blur's nine taps, in taps apart: its weights, truncated, give 1.689.
    static constexpr float kFocusTapsDeviation = 1.689f;
    // Bloom takes only light past white (1, in the scene's linear light), eased in from white and whole past 1.5, so that nothing the game's art draws
    // as white or less blooms, however bright: only what's added past it, and surfaces giving off light of their own.
    static constexpr float kBloomThreshold = 1.25f;
    static constexpr float kBloomKnee = 0.25f;

    // Depth of field and heat haze, the game's settings given (Focus), at the point in the frame the game drew its own: before the characters, which stay
    // sharp and still. Depth of field: the screen at half size, weighted by how blurred each pixel is to be (focus_down), blurred across and down to the
    // near spread (focus_blur) and laid back by each pixel's own near blur (focus_lay), so nothing in focus bleeds into what isn't; then blurred on to the
    // far spread and laid over that by the far blur, as the game laid its quarter-size copy over its half-size one. Haze: a copy of the screen, bent by
    // distance (haze). Both read the scene's depth, attached to nothing meanwhile.
    void Run(const Tick &tick, const Tick::ApplyFocus &step) {
        const Focus &focus = step.focus;
        const bool   blur = focus.near_blur > 0.0f || focus.far_blur > 0.0f;
        const bool   haze = focus.haze > 0.0f;
        if (drawing_to_ != TextureId::None || split_ || !scene_projection_known_ || depth_read_view_ == VK_NULL_HANDLE || (!blur && !haze)) {
            return;
        }
        LayInterfaceToRead();
        LeaveEncoding(); // so the blur averages light, whatever was drawn before it
        PauseRendering();
        const VkCommandBuffer   commands = frames_[frame_index_].commands;
        constexpr VkImageLayout kAttachment = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        constexpr VkImageLayout kReading = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        const auto make = [&](Image &image, std::uint32_t width, std::uint32_t height, VkImageUsageFlags extra) { MakeWorkImage(commands, image, width, height, extra); };
        CopiesDone(commands);
        Barrier(commands, depth_image_, kAttachment, kReading, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, 1, kDepthAspects);
        Material point;
        point.filter = Filter::Nearest;
        point.wrap_u = point.wrap_v = Wrap::Clamp;
        Material smooth = point;
        smooth.filter = Filter::Linear;
        const VkSampler      nearest = pipelines_.SamplerFor(point);
        const VkSampler      linear = pipelines_.SamplerFor(smooth);
        const VkDescriptorImageInfo depth = {nearest, depth_read_view_, kReading};
        FocusConstants       constants = {};
        std::ranges::copy(scene_unproject_w_, constants.unproject_w);
        if (blur) {
            make(focus_half_[0], (target_width_ + 1) / 2, (target_height_ + 1) / 2, 0);
            make(focus_half_[1], (target_width_ + 1) / 2, (target_height_ + 1) / 2, 0);
            constants.bands[0] = focus.near;
            constants.bands[1] = focus.near_band;
            constants.bands[2] = focus.far;
            constants.bands[3] = focus.far_band;
            constants.extra[0] = focus.near_blur;
            constants.extra[1] = focus.far_blur;
            const std::array<VkDescriptorImageInfo, 2> down = {{{nearest, target_.view, VK_IMAGE_LAYOUT_GENERAL}, depth}};
            FramePass(commands, focus_half_[0], pipelines_.FocusDown(), down, constants, false);
            // Each spread in half-size texels of the frame's height (not a letterbox's bars), less what halving and laying back at full size already
            // spread (about half a texel), as Gaussians add.
            const PixelRect frame = LetterboxedHere() ? FramePixels() : PixelRect{0, 0, static_cast<std::int32_t>(target_width_), static_cast<std::int32_t>(target_height_)};
            const float     height = static_cast<float>(std::max(frame.bottom - frame.top, 1)) * 0.5f;
            const auto      beyond_halving = [&](float spread) { return std::sqrt(std::max(0.0f, spread * height * spread * height - 0.25f)); };
            const float     near_deviation = beyond_halving(std::max(focus.near_spread, 0.0f));
            const float     far_deviation = beyond_halving(std::max({focus.far_spread, focus.near_spread, 0.0f}));
            // A blur's taps stay within a texel and a half of each other, or detail between them would come through as stripes: a wider spread is
            // run in more passes, each of a share, as Gaussians add.
            constexpr float kWidestPass = 1.5f * kFocusTapsDeviation;
            const auto      spread = [&](float deviation) {
                if (deviation <= 0.0f) {
                    return;
                }
                const int   passes = std::min(16, static_cast<int>(std::ceil(deviation * deviation / (kWidestPass * kWidestPass))));
                const float each = deviation / std::sqrt(static_cast<float>(passes));
                for (int pass = 0; pass < passes * 2; pass++) {
                    const int from = pass % 2;
                    constants.extra[2] = from == 0 ? each : 0.0f;
                    constants.extra[3] = from == 0 ? 0.0f : each;
                    const std::array<VkDescriptorImageInfo, 1> along = {{{linear, focus_half_[from].view, VK_IMAGE_LAYOUT_GENERAL}}};
                    FramePass(commands, focus_half_[from ^ 1], pipelines_.FocusBlur(), along, constants, false);
                }
            };
            const std::array<VkDescriptorImageInfo, 2> lay = {{{linear, focus_half_[0].view, VK_IMAGE_LAYOUT_GENERAL}, depth}};
            if (focus.near_blur > 0.0f) {
                spread(near_deviation);
                constants.extra[1] = 0.0f;
                FramePass(commands, target_, pipelines_.FocusLay(), lay, constants, true);
            }
            if (focus.far_blur > 0.0f) {
                // On from the near spread, by what makes the far one.
                spread(focus.near_blur > 0.0f ? std::sqrt(std::max(0.0f, far_deviation * far_deviation - near_deviation * near_deviation)) : far_deviation);
                constants.extra[0] = 0.0f;
                constants.extra[1] = focus.far_blur;
                FramePass(commands, target_, pipelines_.FocusLay(), lay, constants, true);
            }
        }
        if (haze) {
            make(haze_copy_, target_width_, target_height_, VK_IMAGE_USAGE_TRANSFER_DST_BIT);
            VkImageCopy copy = {};
            copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.extent = {target_width_, target_height_, 1};
            vkCmdCopyImage(commands, target_.image, VK_IMAGE_LAYOUT_GENERAL, haze_copy_.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
            CopiesDone(commands);
            // Time from the ticks, so a capture draws the same air each run and a frame between ticks carries it on.
            const double ticks = static_cast<double>(tick.serial) + (moment_ != nullptr ? static_cast<double>(std::min(moment_->at, 1.0f)) - 1.0 : 0.0);
            constants.bands[0] = focus.haze_start;
            constants.bands[1] = std::max(focus.haze_end, focus.haze_start + 1e-3f);
            constants.bands[2] = focus.haze;
            constants.bands[3] = static_cast<float>(std::fmod(ticks / std::max(host_.tick_rate, 1.0), 3600.0));
            // What the bend may reach: the frame, never a letterbox's bars.
            PixelRect frame = {0, 0, static_cast<std::int32_t>(target_width_), static_cast<std::int32_t>(target_height_)};
            if (LetterboxedHere()) {
                frame = Both(frame, FramePixels());
            }
            constants.extra[0] = (static_cast<float>(frame.left) + 0.5f) / static_cast<float>(target_width_);
            constants.extra[1] = (static_cast<float>(frame.top) + 0.5f) / static_cast<float>(target_height_);
            constants.extra[2] = (static_cast<float>(frame.right) - 0.5f) / static_cast<float>(target_width_);
            constants.extra[3] = (static_cast<float>(frame.bottom) - 0.5f) / static_cast<float>(target_height_);
            const std::array<VkDescriptorImageInfo, 2> bend = {{{linear, haze_copy_.view, VK_IMAGE_LAYOUT_GENERAL}, depth}};
            FramePass(commands, target_, pipelines_.Haze(), bend, constants, true);
        }
        Barrier(commands, depth_image_, kReading, kAttachment, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, 1, kDepthAspects);
    }

    // How far the heat bends what's behind it at its strongest, at strength 1: a share of its half width on the screen.
    static constexpr float kHeatBend = 0.12f;

    // Fires' heat (ApplyHeat), at the point in the frame the game drew its own shimmer: the screen as drawn so far copied, and each source's column of
    // rising air laid back over it bent, read against the scene's depth, attached to nothing meanwhile. In the scene, so at the scene's size.
    void Run(const Tick &tick, const Tick::ApplyHeat &step) {
        if (drawing_to_ != TextureId::None || split_ || depth_read_view_ == VK_NULL_HANDLE || pipelines_.Heat() == VK_NULL_HANDLE || step.view >= views_.size()) {
            return;
        }
        Mat4 inverse{};
        if (!Invert(step.projection, &inverse)) {
            return;
        }
        const Mat4 &view = views_[step.view];
        const Mat4 &projection = step.projection;
        // Where a point of the world falls on the screen, 0 to 1 across and down, and its distance from the eye as depth counts it (clip w).
        struct OnScreen {
            float x = 0.0f;
            float y = 0.0f;
            float w = 0.0f;
        };
        const auto place = [&](const std::array<float, 3> &eye) {
            std::array<float, 4> clip = {};
            for (int row = 0; row < 4; row++) {
                clip[row] = projection[row] * eye[0] + projection[4 + row] * eye[1] + projection[8 + row] * eye[2] + projection[12 + row];
            }
            return clip[3] > 1e-3f ? OnScreen{clip[0] / clip[3] * 0.5f + 0.5f, clip[1] / clip[3] * 0.5f + 0.5f, clip[3]} : OnScreen{};
        };
        const auto eye_of = [&](const Vec3 &p) {
            return std::array<float, 3>{view[0] * p.x + view[4] * p.y + view[8] * p.z + view[12], view[1] * p.x + view[5] * p.y + view[9] * p.z + view[13],
                                        view[2] * p.x + view[6] * p.y + view[10] * p.z + view[14]};
        };
        // Time from the ticks, as the haze's, so a capture draws the same air each run and a frame between ticks carries it on.
        const double ticks = static_cast<double>(tick.serial) + (moment_ != nullptr ? static_cast<double>(std::min(moment_->at, 1.0f)) - 1.0 : 0.0);
        const float  time = static_cast<float>(std::fmod(ticks / std::max(host_.tick_rate, 1.0), 3600.0));
        PixelRect    frame = {0, 0, static_cast<std::int32_t>(target_width_), static_cast<std::int32_t>(target_height_)};
        if (LetterboxedHere()) {
            frame = Both(frame, FramePixels());
        }
        heat_placed_.clear();
        const std::size_t end = std::min<std::size_t>(tick.heats.size(), static_cast<std::size_t>(step.first) + step.count);
        for (std::size_t i = step.first; i < end; i++) {
            const HeatSource          &source = tick.heats[i];
            const std::array<float, 3> foot_eye = eye_of(source.position);
            const OnScreen             foot = place(foot_eye);
            const OnScreen             top = place(eye_of({source.position.x, source.position.y + source.height, source.position.z}));
            const OnScreen             side = place({foot_eye[0] + source.radius, foot_eye[1], foot_eye[2]});
            const float                half = std::abs(side.x - foot.x);
            const float                rise = foot.y - top.y;
            if (foot.w <= 0.0f || top.w <= 0.0f || side.w <= 0.0f || !(half > 1e-5f) || !(std::abs(rise) > 1e-5f)) {
                continue;
            }
            // In pixels: the column from a little below its foot to its top, as heat.frag reaches.
            const float low_y = std::min(foot.y + 0.15f * rise, foot.y - rise);
            const float high_y = std::max(foot.y + 0.15f * rise, foot.y - rise);
            // Held to a little past the screen before it's made whole pixels: a fire level with the eye can land far outside it.
            const auto      pixel_x = [&](float uv, bool up) { const float at = std::clamp(uv, -1.0f, 2.0f) * static_cast<float>(target_width_); return static_cast<std::int32_t>(up ? std::ceil(at) : std::floor(at)); };
            const auto      pixel_y = [&](float uv, bool up) { const float at = std::clamp(uv, -1.0f, 2.0f) * static_cast<float>(target_height_); return static_cast<std::int32_t>(up ? std::ceil(at) : std::floor(at)); };
            const PixelRect area = Both(frame, {pixel_x(foot.x - half, false), pixel_y(low_y, false), pixel_x(foot.x + half, true), pixel_y(high_y, true)});
            if (area.right <= area.left || area.bottom <= area.top) {
                continue;
            }
            HeatPlaced placed;
            for (int c = 0; c < 4; c++) {
                placed.constants.unproject_w[c] = inverse[c * 4 + 3];
            }
            placed.constants.column[0] = foot.x;
            placed.constants.column[1] = foot.y;
            placed.constants.column[2] = half;
            placed.constants.column[3] = rise;
            placed.constants.more[0] = foot.w - source.radius;
            placed.constants.more[1] = kHeatBend * source.strength;
            placed.constants.more[2] = time;
            placed.constants.more[3] = std::fmod(std::abs(source.position.x * 0.37f + source.position.z * 0.53f), 6.2831853f); // each fire's air its own
            placed.scissor = {{area.left, area.top}, {static_cast<std::uint32_t>(area.right - area.left), static_cast<std::uint32_t>(area.bottom - area.top)}};
            heat_placed_.push_back(placed);
        }
        if (heat_placed_.empty()) {
            return;
        }
        LayInterfaceToRead();
        PauseRendering();
        const VkCommandBuffer   commands = frames_[frame_index_].commands;
        constexpr VkImageLayout kAttachment = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        constexpr VkImageLayout kReading = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        CopiesDone(commands);
        Barrier(commands, depth_image_, kAttachment, kReading, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, 1, kDepthAspects);
        MakeWorkImage(commands, haze_copy_, target_width_, target_height_, VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        // Only what the columns read: themselves, and as far around as they bend.
        PixelRect reach = {static_cast<std::int32_t>(target_width_), static_cast<std::int32_t>(target_height_), 0, 0};
        for (const HeatPlaced &placed : heat_placed_) {
            const VkRect2D     &area = placed.scissor;
            const float         most = static_cast<float>(target_width_ + target_height_); // held before it's made whole pixels, however strong or near
            const std::int32_t  bend = static_cast<std::int32_t>(std::ceil(std::clamp(placed.constants.more[1] * placed.constants.column[2] * static_cast<float>(target_width_), 0.0f, most))) + 2;
            reach = {std::min(reach.left, area.offset.x - bend), std::min(reach.top, area.offset.y - bend),
                     std::max(reach.right, area.offset.x + static_cast<std::int32_t>(area.extent.width) + bend),
                     std::max(reach.bottom, area.offset.y + static_cast<std::int32_t>(area.extent.height) + bend)};
        }
        reach = Both(reach, {0, 0, static_cast<std::int32_t>(target_width_), static_cast<std::int32_t>(target_height_)});
        VkImageCopy copy = {};
        copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.srcOffset = copy.dstOffset = {reach.left, reach.top, 0};
        copy.extent = {static_cast<std::uint32_t>(reach.right - reach.left), static_cast<std::uint32_t>(reach.bottom - reach.top), 1};
        vkCmdCopyImage(commands, target_.image, VK_IMAGE_LAYOUT_GENERAL, haze_copy_.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
        CopiesDone(commands);
        VkRenderingAttachmentInfo attachment = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        attachment.imageView = target_.view;
        attachment.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        attachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo rendering = {VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea.extent = {target_width_, target_height_};
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &attachment;
        vkCmdBeginRendering(commands, &rendering);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.Heat());
        const VkViewport viewport = {0.0f, 0.0f, static_cast<float>(target_width_), static_cast<float>(target_height_), 0.0f, 1.0f};
        vkCmdSetViewport(commands, 0, 1, &viewport);
        Material point;
        point.filter = Filter::Nearest;
        point.wrap_u = point.wrap_v = Wrap::Clamp;
        Material smooth = point;
        smooth.filter = Filter::Linear;
        const std::array<VkDescriptorImageInfo, 2> reads = {{{pipelines_.SamplerFor(smooth), haze_copy_.view, VK_IMAGE_LAYOUT_GENERAL},
                                                             {pipelines_.SamplerFor(point), depth_read_view_, kReading}}};
        std::array<VkWriteDescriptorSet, 2> writes = {};
        for (std::uint32_t i = 0; i < reads.size(); i++) {
            writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[i].dstBinding = i;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[i].pImageInfo = &reads[i];
        }
        pipelines_.PushDescriptors()(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.FullFrameLayout(), 0, static_cast<std::uint32_t>(writes.size()), writes.data());
        // Each column from the copy taken before any: where two overlap, the later's air is laid over the earlier's.
        for (const HeatPlaced &placed : heat_placed_) {
            vkCmdSetScissor(commands, 0, 1, &placed.scissor);
            vkCmdPushConstants(commands, pipelines_.FullFrameLayout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(placed.constants), &placed.constants);
            vkCmdDraw(commands, 3, 1, 0, 0);
        }
        vkCmdEndRendering(commands);
        CopiesDone(commands); // what's drawn next goes over it
        Barrier(commands, depth_image_, kReading, kAttachment, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, 1, kDepthAspects);
    }

    // Glows (DrawGlows), where the game drew its halos: each hidden a pixel at a time where the scene's depth, as it stands here, is in front of it, and
    // added into an image of their own at bloom's first level's size, which Bloom adds to that level at the finish. Only on the screen, before the
    // split, with linear light and bloom. Given after the scene was finished (an interface or a fade finished it first), when bloom has had its
    // chance, a glow is laid on the screen itself, as it now stands in the display's encoding: spread kGlowLateSpread times as wide, its light
    // shared over that, as bloom would have spread it.
    void Run(const Tick &tick, const Tick::DrawGlows &step) {
        if (drawing_to_ != TextureId::None || split_ || !host_.linear || !(bloom_now_ > 0.0f) || depth_read_view_ == VK_NULL_HANDLE ||
            pipelines_.Glow() == VK_NULL_HANDLE) {
            return;
        }
        const bool late = !scene_linear_;
        // At bloom's first level's size, as Bloom makes it; late, at the screen's.
        const std::uint32_t width = late ? target_width_ : std::max(1u, (target_width_ + 1) / 2);
        const std::uint32_t height = late ? target_height_ : std::max(1u, (target_height_ + 1) / 2);
        glows_placed_.clear();
        const std::size_t end = std::min<std::size_t>(tick.glows.size(), static_cast<std::size_t>(step.first) + step.count);
        for (std::size_t i = step.first; i < end; i++) {
            const Tick::GlowRecord &record = tick.glows[i];
            if (record.view >= views_.size()) {
                continue;
            }
            const Mat4 &view = views_[record.view];
            const Mat4 &projection = record.projection;
            Mat4        inverse{};
            if (projection[15] != 0.0f || !Invert(projection, &inverse)) {
                continue; // a glow is seen in perspective
            }
            const Vec3                &p = record.glow.position;
            const std::array<float, 3> eye = {view[0] * p.x + view[4] * p.y + view[8] * p.z + view[12], view[1] * p.x + view[5] * p.y + view[9] * p.z + view[13],
                                              view[2] * p.x + view[6] * p.y + view[10] * p.z + view[14]};
            std::array<float, 4>       clip = {};
            for (int row = 0; row < 4; row++) {
                clip[row] = projection[row] * eye[0] + projection[4 + row] * eye[1] + projection[8 + row] * eye[2] + projection[12 + row];
            }
            // In front of the eye by more than its own size: a glow the camera stands in isn't seen as one.
            if (!(clip[3] > record.glow.size)) {
                continue;
            }
            // Its radius on the screen, from how far across a point its size beside it falls. Never under kGlowLeastPixels of the image it's drawn
            // into: a far glow keeps its light, spread over that, so a distant lamp is still a point that blooms, as the eye sees one.
            float       across = std::abs(projection[0]) * record.glow.size / clip[3] * 0.5f;
            float       down = std::abs(projection[5]) * record.glow.size / clip[3] * 0.5f;
            float       dimmed = 1.0f;
            if (late) {
                across *= kGlowLateSpread;
                down *= kGlowLateSpread;
                dimmed = bloom_now_ / (kGlowLateSpread * kGlowLateSpread);
            }
            const float pixels = std::min(across * static_cast<float>(width), down * static_cast<float>(height));
            if (pixels < kGlowLeastPixels && pixels > 0.0f) {
                const float grown = kGlowLeastPixels / pixels;
                across *= grown;
                down *= grown;
                dimmed /= grown * grown;
            }
            GlowConstants constants = {};
            for (int c = 0; c < 4; c++) {
                constants.unproject_w[c] = inverse[c * 4 + 3];
            }
            constants.place[0] = clip[0] / clip[3] * 0.5f + 0.5f;
            constants.place[1] = clip[1] / clip[3] * 0.5f + 0.5f;
            constants.place[2] = across;
            constants.place[3] = down;
            constants.color[0] = record.glow.color.r * dimmed;
            constants.color[1] = record.glow.color.g * dimmed;
            constants.color[2] = record.glow.color.b * dimmed;
            constants.color[3] = clip[3] - std::max(record.glow.size, record.glow.seen_through);
            if (constants.place[0] + across <= 0.0f || constants.place[0] - across >= 1.0f || constants.place[1] + down <= 0.0f || constants.place[1] - down >= 1.0f ||
                !(across > 0.0f) || !(down > 0.0f)) {
                continue;
            }
            glows_placed_.push_back(constants);
        }
        if (glows_placed_.empty()) {
            return;
        }
        PauseRendering();
        const VkCommandBuffer   commands = frames_[frame_index_].commands;
        constexpr VkImageLayout kAttachment = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        constexpr VkImageLayout kReading = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        CopiesDone(commands);
        Barrier(commands, depth_image_, kAttachment, kReading, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, 1, kDepthAspects);
        if (!late) {
            MakeWorkImage(commands, glow_image_, width, height, 0);
        }
        VkRenderingAttachmentInfo attachment = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        attachment.imageView = late ? target_.view : glow_image_.view;
        attachment.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        attachment.loadOp = late || glows_drawn_ ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR; // cleared by the frame's first
        attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        attachment.clearValue.color = {{0.0f, 0.0f, 0.0f, 0.0f}};
        VkRenderingInfo rendering = {VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea.extent = {width, height};
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &attachment;
        vkCmdBeginRendering(commands, &rendering);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.Glow());
        const VkViewport viewport = {0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
        vkCmdSetViewport(commands, 0, 1, &viewport);
        Material point;
        point.filter = Filter::Nearest;
        point.wrap_u = point.wrap_v = Wrap::Clamp;
        const VkDescriptorImageInfo depth = {pipelines_.SamplerFor(point), depth_read_view_, kReading};
        VkWriteDescriptorSet        write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo = &depth;
        pipelines_.PushDescriptors()(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.FullFrameLayout(), 0, 1, &write);
        const auto pixel = [](float at, std::uint32_t size, bool up) {
            const float held = std::clamp(at, 0.0f, 1.0f) * static_cast<float>(size);
            return static_cast<std::int32_t>(up ? std::ceil(held) : std::floor(held));
        };
        // Cleared whole by the first, though nothing may land: so a glow drawn nowhere still leaves the image clean for Bloom.
        const VkRect2D whole = {{0, 0}, {width, height}};
        vkCmdSetScissor(commands, 0, 1, &whole);
        for (const GlowConstants &constants : glows_placed_) {
            const float    *place = constants.place;
            PixelRect area = {pixel(place[0] - place[2], width, false), pixel(place[1] - place[3], height, false), pixel(place[0] + place[2], width, true),
                              pixel(place[1] + place[3], height, true)};
            if (late && LetterboxedHere()) {
                area = Both(area, FramePixels()); // the screen's bars stay black
            }
            if (area.right <= area.left || area.bottom <= area.top) {
                continue;
            }
            const VkRect2D scissor = {{area.left, area.top}, {static_cast<std::uint32_t>(area.right - area.left), static_cast<std::uint32_t>(area.bottom - area.top)}};
            vkCmdSetScissor(commands, 0, 1, &scissor);
            vkCmdPushConstants(commands, pipelines_.FullFrameLayout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(constants), &constants);
            vkCmdDraw(commands, 3, 1, 0, 0);
        }
        vkCmdEndRendering(commands);
        glows_drawn_ = glows_drawn_ || !late;
        CopiesDone(commands);
        Barrier(commands, depth_image_, kReading, kAttachment, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, 1, kDepthAspects);
    }

    // Fires' flames (AddFire): added to the screen as light, while it holds the linear scene; once the frame's light has ended, nothing (the flame's
    // light past white has nothing left to bloom it). Each one drawn over its own part of the screen, as a glow is. One that glows (Fire::glow) is
    // drawn again at that share of its light into the frame's glows (as DrawGlows), so bloom spreads its glow from the flame's own shape.
    void Run(const Tick &tick, const Tick::DrawFires &step) {
        if (drawing_to_ != TextureId::None || split_ || !scene_linear_ || depth_read_view_ == VK_NULL_HANDLE || pipelines_.Fire() == VK_NULL_HANDLE) {
            return;
        }
        // The flame is light. While the game's blends hold the screen in its encoding, it waits for the screen to hold light again (LeaveEncoding,
        // or the scene's finish) and goes on with the others waiting: the screen converted each way once, not for every flame among the game's
        // effects (the opening's torches, two dozen times a frame). Light adds, so the order among the effects barely shows; what stands in front
        // still hides it, by depth.
        if (scene_encoded_) {
            fires_waiting_.push_back(step);
            return;
        }
        DrawFlames(tick, std::span(&step, 1));
    }

    // The flames of these steps, placed and drawn on the screen holding light, and their glows.
    void DrawFlames(const Tick &tick, std::span<const Tick::DrawFires> steps) {
        const double ticks = static_cast<double>(tick.serial) + (moment_ != nullptr ? static_cast<double>(std::min(moment_->at, 1.0f)) - 1.0 : 0.0);
        const float  time = static_cast<float>(std::fmod(ticks / std::max(host_.tick_rate, 1.0), 3600.0));
        fires_placed_.clear();
        for (const Tick::DrawFires &step : steps) {
            const std::size_t end = std::min<std::size_t>(tick.fires.size(), static_cast<std::size_t>(step.first) + step.count);
            for (std::size_t i = step.first; i < end; i++) {
                const Tick::FireRecord &record = tick.fires[i];
                if (record.view >= views_.size()) {
                    continue;
                }
                const Mat4 &view = views_[record.view];
                const Mat4 &projection = record.projection;
                Mat4        inverse{};
                if (projection[15] != 0.0f || !Invert(projection, &inverse)) {
                    continue; // a flame is seen in perspective
                }
                const Vec3                &p = record.fire.position;
                const std::array<float, 3> eye = {view[0] * p.x + view[4] * p.y + view[8] * p.z + view[12], view[1] * p.x + view[5] * p.y + view[9] * p.z + view[13],
                                                  view[2] * p.x + view[6] * p.y + view[10] * p.z + view[14]};
                std::array<float, 4>       clip = {};
                for (int row = 0; row < 4; row++) {
                    clip[row] = projection[row] * eye[0] + projection[4 + row] * eye[1] + projection[8 + row] * eye[2] + projection[12 + row];
                }
                // One the camera comes right up to fades as it nears, rather than going out at once; one it stands in isn't seen.
                if (!(clip[3] > record.fire.width * 0.25f)) {
                    continue;
                }
                const float nearing = std::clamp((clip[3] - record.fire.width * 0.25f) / std::max(record.fire.height - record.fire.width * 0.25f, 1e-3f), 0.0f, 1.0f);
                // Up the screen is less: a flame stands up the screen, whichever way the projection takes its rows.
                const float   across = std::abs(projection[0]) * record.fire.width / clip[3] * 0.25f;
                const float   tall = std::abs(projection[5]) * record.fire.height / clip[3] * 0.5f;
                FireConstants constants = {};
                for (int c = 0; c < 4; c++) {
                    constants.unproject_w[c] = inverse[c * 4 + 3];
                }
                constants.place[0] = clip[0] / clip[3] * 0.5f + 0.5f;
                constants.place[1] = clip[1] / clip[3] * 0.5f + 0.5f;
                constants.place[2] = across;
                constants.place[3] = tall;
                constants.light[0] = record.fire.light.r;
                constants.light[1] = record.fire.light.g;
                constants.light[2] = record.fire.light.b;
                constants.light[3] = clip[3];
                constants.body[0] = record.fire.width * 0.5f;
                constants.body[1] = record.fire.seen_through;
                constants.body[2] = record.fire.cupped ? kCupFoot : 1.0f;
                const auto key = static_cast<std::uint64_t>(record.fire.key);
                constants.more[0] = time;
                constants.more[1] = static_cast<float>((key * 2654435761ull) % 1000ull) * 0.37f; // its own phase, from who it is
                constants.more[2] = record.fire.fog * nearing * nearing * (3.0f - 2.0f * nearing);
                constants.more[3] = std::isfinite(record.fire.glow) ? std::max(record.fire.glow, 0.0f) : 0.0f; // its glow's, until drawn on the screen
                constants.shape[0] = std::isfinite(record.fire.calm) ? std::clamp(record.fire.calm, 0.0f, 1.0f) : 0.0f;
                const float hue[3] = {record.fire.hue.r, record.fire.hue.g, record.fire.hue.b};
                const float brightest = std::max({hue[0], hue[1], hue[2]});
                for (int c = 0; c < 3; c++) {
                    constants.shape[c + 1] = std::isfinite(brightest) && brightest > 0.0f && std::isfinite(hue[c]) ? std::clamp(hue[c] / brightest, 0.0f, 1.0f) : 0.0f;
                }
                if (constants.place[0] + across <= 0.0f || constants.place[0] - across >= 1.0f || constants.place[1] <= 0.0f ||
                    constants.place[1] - tall * 1.15f >= 1.0f || !(across > 0.0f) || !(tall > 0.0f)) {
                    continue;
                }
                fires_placed_.push_back(constants);
            }
        }
        if (fires_placed_.empty()) {
            return;
        }
        PauseRendering();
        const VkCommandBuffer   commands = frames_[frame_index_].commands;
        constexpr VkImageLayout kAttachment = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        constexpr VkImageLayout kReading = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        CopiesDone(commands);
        Barrier(commands, depth_image_, kAttachment, kReading, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, 1, kDepthAspects);
        Material point;
        point.filter = Filter::Nearest;
        point.wrap_u = point.wrap_v = Wrap::Clamp;
        const VkDescriptorImageInfo depth = {pipelines_.SamplerFor(point), depth_read_view_, kReading};
        const auto pixel = [](float at, std::uint32_t size, bool up) {
            const float held = std::clamp(at, 0.0f, 1.0f) * static_cast<float>(size);
            return static_cast<std::int32_t>(up ? std::ceil(held) : std::floor(held));
        };
        // Into the screen, or (glowing) into the frame's glows at bloom's first level's size, cleared by the frame's first as DrawGlows does.
        const auto draw = [&](bool glowing) {
            const std::uint32_t width = glowing ? std::max(1u, (target_width_ + 1) / 2) : target_width_;
            const std::uint32_t height = glowing ? std::max(1u, (target_height_ + 1) / 2) : target_height_;
            if (glowing) {
                MakeWorkImage(commands, glow_image_, width, height, 0);
            }
            VkRenderingAttachmentInfo attachment = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            attachment.imageView = glowing ? glow_image_.view : target_.view;
            attachment.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            attachment.loadOp = glowing && !glows_drawn_ ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
            attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            attachment.clearValue.color = {{0.0f, 0.0f, 0.0f, 0.0f}};
            VkRenderingInfo rendering = {VK_STRUCTURE_TYPE_RENDERING_INFO};
            rendering.renderArea.extent = {width, height};
            rendering.layerCount = 1;
            rendering.colorAttachmentCount = 1;
            rendering.pColorAttachments = &attachment;
            vkCmdBeginRendering(commands, &rendering);
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.Fire());
            const VkViewport viewport = {0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
            vkCmdSetViewport(commands, 0, 1, &viewport);
            VkWriteDescriptorSet write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            write.pImageInfo = &depth;
            pipelines_.PushDescriptors()(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.FullFrameLayout(), 0, 1, &write);
            for (FireConstants constants : fires_placed_) {
                if (glowing && !(constants.more[3] > 0.0f)) {
                    continue;
                }
                if (!glowing) {
                    constants.more[3] = 1.0f;
                } else if (const float pixels = constants.place[2] * static_cast<float>(width); pixels < kFlameGlowLeastPixels && pixels > 0.0f) {
                    // A far flame's glow never under kFlameGlowLeastPixels across its half width: its light shared over that, so it doesn't
                    // brighten and dim as it falls between the pixels.
                    const float grown = kFlameGlowLeastPixels / pixels;
                    constants.place[2] *= grown;
                    constants.place[3] *= grown;
                    constants.more[3] /= grown * grown;
                }
                const float *place = constants.place;
                // From its tip to a little below its foot, where it fades in.
                PixelRect area = {pixel(place[0] - place[2], width, false), pixel(place[1] - place[3], height, false), pixel(place[0] + place[2], width, true),
                                  pixel(place[1] + place[3] * 0.15f, height, true)};
                if (!glowing && LetterboxedHere()) {
                    area = Both(area, FramePixels()); // the screen's bars stay black
                }
                if (area.right <= area.left || area.bottom <= area.top) {
                    continue;
                }
                const VkRect2D scissor = {{area.left, area.top}, {static_cast<std::uint32_t>(area.right - area.left), static_cast<std::uint32_t>(area.bottom - area.top)}};
                vkCmdSetScissor(commands, 0, 1, &scissor);
                vkCmdPushConstants(commands, pipelines_.FullFrameLayout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(constants), &constants);
                vkCmdDraw(commands, 3, 1, 0, 0);
            }
            vkCmdEndRendering(commands);
        };
        draw(false);
        NoteWritten();
        // Only the screen's, before the split, with bloom to spread it (as DrawGlows).
        const bool glows = bloom_now_ > 0.0f && std::any_of(fires_placed_.begin(), fires_placed_.end(), [](const FireConstants &c) { return c.more[3] > 0.0f; });
        if (glows) {
            if (glows_drawn_) {
                CopiesDone(commands); // what's already in the frame's glows, written before
            }
            draw(true);
            glows_drawn_ = true;
        }
        CopiesDone(commands);
        Barrier(commands, depth_image_, kReading, kAttachment, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, 1, kDepthAspects);
    }

    // EndLinearLight: the screen finished in place now, whatever's still to come.
    void Run(const Tick &, const Tick::EndLinear &) {
        FinishScene();
    }

    // An image a pass works in, at the scene's format, made the first time it's wanted (and freed with the screen's size).
    void MakeWorkImage(VkCommandBuffer commands, Image &image, std::uint32_t width, std::uint32_t height, VkImageUsageFlags extra) {
        if (image.image == VK_NULL_HANDLE) {
            image = gpu_.MakeImage(width, height, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | extra, kSceneFormat);
            Barrier(commands, image.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                    VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
        }
    }

    // A full-frame pass over one image, at its own size: replacing it, or laid over what's there (keep), on the screen only within the frame.
    template <typename Constants>
    void FramePass(VkCommandBuffer commands, const Image &to, VkPipeline pipeline, std::span<const VkDescriptorImageInfo> reads, const Constants &constants, bool keep) {
        static_assert(sizeof(Constants) <= kFullFrameConstantBytes);
        VkRenderingAttachmentInfo attachment = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        attachment.imageView = to.view;
        attachment.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        attachment.loadOp = keep ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo rendering = {VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea.extent = {to.width, to.height};
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &attachment;
        vkCmdBeginRendering(commands, &rendering);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        const VkViewport viewport = {0.0f, 0.0f, static_cast<float>(to.width), static_cast<float>(to.height), 0.0f, 1.0f};
        PixelRect        area = {0, 0, static_cast<std::int32_t>(to.width), static_cast<std::int32_t>(to.height)};
        if (keep && &to == &target_ && LetterboxedHere()) {
            area = Both(area, FramePixels());
        }
        const VkRect2D scissor = {{area.left, area.top}, {static_cast<std::uint32_t>(std::max(0, area.right - area.left)), static_cast<std::uint32_t>(std::max(0, area.bottom - area.top))}};
        vkCmdSetViewport(commands, 0, 1, &viewport);
        vkCmdSetScissor(commands, 0, 1, &scissor);
        std::array<VkWriteDescriptorSet, kFullFrameImages> writes = {};
        for (std::uint32_t i = 0; i < reads.size(); i++) {
            writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[i].dstBinding = i;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[i].pImageInfo = &reads[i];
        }
        pipelines_.PushDescriptors()(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.FullFrameLayout(), 0, static_cast<std::uint32_t>(reads.size()), writes.data());
        vkCmdPushConstants(commands, pipelines_.FullFrameLayout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(constants), &constants);
        vkCmdDraw(commands, 3, 1, 0, 0);
        vkCmdEndRendering(commands);
        CopiesDone(commands); // the next pass reads what this one wrote
    }

    void Run(const Tick &, const Tick::ClearShadowVolumes &step) {
        if (drawing_to_ == TextureId::None) {
            SplitForPass();
            LayInterface();
            ScreenDepth(step.interface_depth);
        }
        EnsureRendering();
        if (!rendering_depth_) {
            return;
        }
        VkClearAttachment attachment = {};
        attachment.aspectMask = VK_IMAGE_ASPECT_STENCIL_BIT;
        attachment.clearValue.depthStencil = {0.0f, 0};
        VkClearRect rect = {{{0, 0}, {Drawing().width, Drawing().height}}, 0, 1};
        scene_depth_touched_ = scene_depth_touched_ || rendering_scene_depth_;
        vkCmdClearAttachments(frames_[frame_index_].commands, 1, &attachment, 1, &rect);
    }

    // Whether a mesh is foliage drawn depth first (the play loop's pre-pass): a lit plant's solid cut-out (not soft-edged, whose edges blend; not
    // blended; no shadow volume's stencil, which would count twice), on the scene's screen against its depth, testing it nearer or equal (a strict
    // test would let the later of two cards at one depth win, where the first did) and writing it, of the tick's own vertices.
    bool Prepasses(const Tick &tick, std::uint32_t index) const {
        if (!PrepassOn() || index >= tick.meshes.size() || index >= kMostObjects) {
            return false;
        }
        const Tick::MeshRecord &record = tick.meshes[index];
        const Material         &material = record.draw.material;
        return record.draw.foliage && !record.immediate && !record.grass && !record.draw.shadow_only && !record.interface_target && !record.interface_depth &&
               record.classed.draw_class == DrawClass::Cutout && record.classed.rule != ClassRule::SoftEdges && !record.draw.refracts && !Pathed(record.draw) &&
               material.blend == Blend::Opaque && material.shadow_volume == ShadowVolume::None && material.writes_color && material.depth_write &&
               material.depth_test == DepthTest::NearerOrEqual &&
               drawing_to_ == TextureId::None && !split_ && meshes_.contains(record.draw.mesh);
    }

    void Run(const Tick &tick, const Tick::Mesh &step) {
        const Tick::MeshRecord &record = tick.meshes[step.index];
        if (record.draw.shadow_only) {
            return; // cast in the sun's shadows (RenderShadows), never seen
        }
        RemakeStaleMips();
        if (drawing_to_ == TextureId::None) {
            if (record.interface_target) {
                interface_holds_own_ = true;
                EnsureInterfaceDepth();
                DrawIntoInterface();
            } else {
                SplitForPass(record.classed.draw_class == DrawClass::Interface);
                LayInterface();
                CoverFlames(record.draw.material);
                FollowKind(record.classed, record.draw.material, Pathed(record.draw));
                ScreenDepth(record.interface_depth);
                NoteSceneFog(record);
            }
        }
        const std::int32_t      match = Moving() ? link_.meshes[step.index] : -1;
        if (step.index >= kMostObjects) {
            dropped_++;
            return;
        }
        if (!record.immediate) {
            const Mesh &mesh = meshes_.at(record.draw.mesh);
            // A posed mesh's previous positions are its own; one never posed stood where it is.
            const VkBuffer previous = mesh.previous.buffer != VK_NULL_HANDLE ? mesh.previous.buffer : mesh.vertices.buffer;
            // The grass's places the frame before are packed, three floats each (grass.comp).
            const VkDeviceSize stride = record.grass ? 3 * sizeof(float) : sizeof(GpuVertex3D);
            // The first of a run of foliage drawn here lays the run's depth (the play loop's pre-pass), each as its colour will be drawn.
            if (const auto first = std::ranges::find(prepass_run_, step.index); first != prepass_run_.end()) {
                prepass_ = Prepass::Depth;
                for (auto it = first; it != prepass_run_.end(); ++it) {
                    const Tick::MeshRecord &member = tick.meshes[*it];
                    const Mesh             &laid = meshes_.at(member.draw.mesh);
                    const VkBuffer          before = laid.previous.buffer != VK_NULL_HANDLE ? laid.previous.buffer : laid.vertices.buffer;
                    RecordMesh(member.draw, member.classed, *it, laid.vertices.buffer, 0, laid.indices.buffer, 0, {before, 0, sizeof(GpuVertex3D)});
                    prepassed_[*it] = 1;
                }
                prepass_run_.clear();
            }
            prepass_ = prepassed_[step.index] != 0 ? Prepass::Colour : Prepass::None;
            RecordMesh(record.draw, record.classed, step.index, mesh.vertices.buffer, 0, mesh.indices.buffer, 0, {previous, 0, stride});
            prepass_ = Prepass::None;
            return;
        }
        Frame                    &frame = frames_[frame_index_];
        std::span<const Vertex3D> vertices = tick.Vertices(record.first_vertex, record.vertex_count);
        if (match >= 0 && link_.blend[step.index] != 0) {
            const Tick::MeshRecord &earlier = before_->meshes[static_cast<std::size_t>(match)];
            BlendVertices(before_->Vertices(earlier.first_vertex, earlier.vertex_count), vertices, moment_->at, &blended_);
            vertices = blended_;
        }
        const auto         indices = tick.Indices(record);
        const VkDeviceSize vertex_bytes = vertices.size() * sizeof(GpuVertex3D);
        const bool         motion = MotionHere(); // only the screen has motion
        const VkDeviceSize previous_bytes = motion ? vertices.size() * sizeof(Vec3) + 16 : 0;
        // Placed already for the sun's shadow, from the same vertices at the same moment: drawn from there.
        const bool placed = step.index < placed_immediates_.size() && placed_immediates_[step.index].placed;
        if (uploads_used_ + (placed ? 0 : vertex_bytes + indices.size_bytes() + 16) + previous_bytes + restoring_bytes_ > kUploadBytes) {
            dropped_++;
            return;
        }
        auto              *base = static_cast<std::uint8_t *>(frame.uploads.mapped);
        VkDeviceSize       vertex_offset = 0;
        VkDeviceSize       index_offset = 0;
        if (placed) {
            vertex_offset = placed_immediates_[step.index].vertex_offset;
            index_offset = placed_immediates_[step.index].index_offset;
        } else {
            vertex_offset = uploads_used_;
            WriteVertices(reinterpret_cast<GpuVertex3D *>(base + vertex_offset), vertices);
            index_offset = (vertex_offset + vertex_bytes + 3) & ~VkDeviceSize{3};
            std::memcpy(base + index_offset, indices.data(), indices.size_bytes());
            uploads_used_ = (index_offset + indices.size_bytes() + 15) & ~VkDeviceSize{15};
        }
        Previous previous = {frame.uploads.buffer, vertex_offset, sizeof(GpuVertex3D)};
        if (motion) {
            // Kept as drawn, for the next frame; and where the frame before drew the same points, packed beside them.
            History &now = history_[history_now_];
            now.first_position[step.index] = static_cast<std::uint32_t>(now.positions.size());
            now.position_count[step.index] = static_cast<std::uint32_t>(vertices.size());
            for (const Vertex3D &vertex : vertices) {
                now.positions.push_back(vertex.position);
            }
            const History     &before = history_[history_now_ ^ 1];
            const std::int32_t earlier = record.draw.rebuilt ? -1 : Earlier(link_.meshes, step.index);
            if (earlier >= 0 && static_cast<std::size_t>(earlier) < before.position_count.size() &&
                before.position_count[static_cast<std::size_t>(earlier)] == vertices.size()) {
                const VkDeviceSize previous_offset = uploads_used_;
                std::memcpy(base + previous_offset, before.positions.data() + before.first_position[static_cast<std::size_t>(earlier)], vertices.size() * sizeof(Vec3));
                uploads_used_ = (previous_offset + vertices.size() * sizeof(Vec3) + 15) & ~VkDeviceSize{15};
                previous = {frame.uploads.buffer, previous_offset, sizeof(Vec3)};
            }
        }
        RecordMesh(record.draw, record.classed, step.index, frame.uploads.buffer, vertex_offset, frame.uploads.buffer, index_offset, previous);
    }

    void Run(const Tick &tick, const Tick::Flat &step) {
        RemakeStaleMips();
        const Tick::FlatRecord   &record = tick.flats[step.index];
        if (drawing_to_ == TextureId::None) {
            if (record.interface_target) {
                interface_holds_own_ = interface_holds_own_ || !record.of_screen;
                DrawIntoInterface();
            } else {
                SplitForPass(record.classed.draw_class == DrawClass::Interface && !record.of_screen);
                if (EndsLinear(record)) {
                    FinishScene();
                }
                LayInterface();
                CoverFlames(record.material);
                FollowKind(record.classed, record.material);
                ScreenDepth(record.interface_depth);
                if (DarkenShadowsByFog(tick, record)) {
                    return;
                }
            }
        }
        const std::span<const Vertex2D> seen = tick.FlatVertices(record);
        std::span<const Vertex2D>       vertices = seen;
        // A picture of the screen, taken again for this frame, already stands where this frame's camera put things: carrying it would move it twice.
        const bool of_screen = OfScreen(record.material.albedo);
        if (moment_ != nullptr && drawing_to_ != TextureId::None) {
            NoteOfScreen(drawing_to_, of_screen);
        }
        const bool                carried = record.scene >= 0 && !of_screen;
        const Image              &drawing = Drawing();
        const ClipMapping         mapping = {2.0f * drawing.scale_x / static_cast<float>(drawing.width), 2.0f * drawing.scale_y / static_cast<float>(drawing.height),
                                             2.0f * drawing.offset_x / static_cast<float>(drawing.width) - 1.0f, 2.0f * drawing.offset_y / static_cast<float>(drawing.height) - 1.0f};
        if (carried && carries_[static_cast<std::size_t>(record.scene)]) {
            carried_.assign(seen.begin(), seen.end());
            if (CarrySprite(carried_, mapping, *carries_[static_cast<std::size_t>(record.scene)])) {
                vertices = carried_;
            }
        }
        // Where the frame before drew it: carried to that frame's camera, or, its camera standing as the tick's, the tick's own place.
        std::span<const Vertex2D> earlier;
        if (carried && MotionHere() && follows_ != Follows::Nothing) {
            if (earlier_carries_[static_cast<std::size_t>(record.scene)]) {
                earlier_carried_.assign(seen.begin(), seen.end());
                if (CarrySprite(earlier_carried_, mapping, *earlier_carries_[static_cast<std::size_t>(record.scene)])) {
                    earlier = earlier_carried_;
                }
            } else if (vertices.data() != seen.data()) {
                earlier = seen;
            }
        }
        Record2D(tick, record, vertices, earlier);
    }

    void Run(const Tick &tick, const Tick::UpdateMesh &step) {
        const Tick::MeshUpdateRecord &update = tick.mesh_updates[step.index];
        if (update.Posed()) {
            RunPose(tick, update, step.index);
            return;
        }
        std::span<const Vertex3D>     vertices = tick.Vertices(update.first_vertex, update.vertex_count);
        bool                          place = true;
        if (moment_ != nullptr) {
            const std::int32_t pose = Moving() ? link_.poses[step.index] : -1;
            if (pose >= 0) {
                const Tick::MeshUpdateRecord &earlier = before_->mesh_updates[static_cast<std::size_t>(pose)];
                BlendVertices(before_->Vertices(earlier.first_vertex, earlier.vertex_count), vertices, moment_->at, &blended_);
                vertices = blended_;
            } else if (rewrites_.repeated[step.index] == 0) {
                place = false; // the mesh already holds it, and only a range rewritten during the tick needs each rewrite again
            }
        }
        if (place) {
            PlaceInMesh(update, vertices);
        }
        if (keeps_history_) {
            PlacePrevious(update, step.index, vertices);
        }
    }

    // A skinned mesh posed: between ticks, its joints a way from the pose it moves on from to this one.
    void RunPose(const Tick &tick, const Tick::MeshUpdateRecord &update, std::size_t index) {
        std::span<const Mat4>        joints = tick.Joints(update);
        std::span<const MorphWeight> morphs = tick.Morphs(update);
        bool                         place = true;
        if (moment_ != nullptr) {
            const std::int32_t pose = Moving() ? link_.poses[index] : -1;
            if (pose >= 0) {
                const Tick::MeshUpdateRecord &earlier = before_->mesh_updates[static_cast<std::size_t>(pose)];
                BlendJoints(meshes_.at(update.mesh), before_->Joints(earlier), joints, moment_->at);
                joints = blended_joints_;
                BlendMorphs(before_->Morphs(earlier), morphs, moment_->at, &blended_morphs_);
                morphs = blended_morphs_;
            } else if (rewrites_.repeated[index] == 0) {
                place = false; // the mesh already holds it, and only a mesh posed more than once in the tick needs each pose again
            }
        }
        Mesh &mesh = meshes_.at(update.mesh);
        if (place) {
            mesh.fresh = 2;
            Skin(mesh, mesh.vertices.buffer, joints, morphs);
        }
        if (keeps_history_) {
            PreviousPose(update, index, joints, morphs);
        }
    }

    // The targets a pose a way between two weighs: each target's weight in either, blended (four at most, two from each).
    static void BlendMorphs(std::span<const MorphWeight> from, std::span<const MorphWeight> to, float moment, std::vector<MorphWeight> *out) {
        out->clear();
        const auto add = [&](std::uint32_t target, float weight) {
            for (MorphWeight &had : *out) {
                if (had.target == target) {
                    had.weight += weight;
                    return;
                }
            }
            out->push_back({target, weight});
        };
        for (const MorphWeight &morph : from) {
            add(morph.target, morph.weight * (1.0f - moment));
        }
        for (const MorphWeight &morph : to) {
            add(morph.target, morph.weight * moment);
        }
    }

    // A pose a way between two: each joint turned about its parent, the parent's way placed first, so the joints of a limb stay together as it
    // swings; a root, or a joint whose parent can't be undone, between the two places it has in the mesh.
    void BlendJoints(const Mesh &mesh, std::span<const Mat4> from, std::span<const Mat4> to, float moment) {
        blended_joints_.resize(to.size());
        for (std::size_t j = 0; j < to.size(); j++) {
            const std::int32_t parent = mesh.parents[j];
            Mat4               from_parent;
            Mat4               to_parent;
            if (parent >= 0 && Invert(from[static_cast<std::size_t>(parent)], &from_parent) && Invert(to[static_cast<std::size_t>(parent)], &to_parent)) {
                Mat4 local;
                Interpolate(Multiply(from_parent, from[j]), Multiply(to_parent, to[j]), moment, &local);
                blended_joints_[j] = Multiply(blended_joints_[static_cast<std::size_t>(parent)], local);
            } else {
                Interpolate(from[j], to[j], moment, &blended_joints_[j]);
            }
        }
    }

    // As PlacePrevious, for a skinned mesh: posed in its previous positions as the frame shown before posed it, its joints kept for the next frame.
    void PreviousPose(const Tick::MeshUpdateRecord &update, std::size_t index, std::span<const Mat4> joints, std::span<const MorphWeight> morphs) {
        Mesh &mesh = meshes_.at(update.mesh);
        KeepPrevious(mesh);
        mesh.fresh = 2;
        History &now = history_[history_now_];
        now.joint_first[index] = static_cast<std::uint32_t>(now.joints.size());
        now.joint_count[index] = static_cast<std::uint32_t>(joints.size());
        now.joints.insert(now.joints.end(), joints.begin(), joints.end());
        now.morph_first[index] = static_cast<std::uint32_t>(now.morphs.size());
        now.morph_count[index] = static_cast<std::uint32_t>(morphs.size());
        now.morphs.insert(now.morphs.end(), morphs.begin(), morphs.end());
        const History               &before = history_[history_now_ ^ 1];
        const std::int32_t           earlier = Earlier(link_.poses, index);
        std::span<const Mat4>        was = joints;
        std::span<const MorphWeight> was_morphed = morphs;
        if (earlier >= 0 && static_cast<std::size_t>(earlier) < before.joint_count.size() && before.joint_count[static_cast<std::size_t>(earlier)] == joints.size()) {
            was = std::span(before.joints).subspan(before.joint_first[static_cast<std::size_t>(earlier)], joints.size());
            was_morphed = std::span(before.morphs).subspan(before.morph_first[static_cast<std::size_t>(earlier)], before.morph_count[static_cast<std::size_t>(earlier)]);
        }
        Skin(mesh, mesh.previous.buffer, was, was_morphed, false);
    }

    // A mesh's previous positions, made the first time it's posed: everything else in it stands where the mesh has it.
    void KeepPrevious(Mesh &mesh) {
        if (mesh.previous.buffer != VK_NULL_HANDLE) {
            return;
        }
        const VkDeviceSize bytes = std::max<VkDeviceSize>(mesh.vertex_count * sizeof(GpuVertex3D), 16);
        mesh.previous = gpu_.MakeBuffer(bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                                   (mesh.inverse_binds.empty() ? 0u : VK_BUFFER_USAGE_STORAGE_BUFFER_BIT), Gpu::Placement::Device);
        const VkBufferCopy whole = {0, 0, bytes};
        Recording([&](VkCommandBuffer commands) {
            vkCmdCopyBuffer(commands, mesh.vertices.buffer, mesh.previous.buffer, 1, &whole);
            CopiesDone(commands);
        });
    }

    // Each joint's pose times its inverse bind, and the inverse transpose of its turn for normals (skin.comp's Joint).
    static void WritePalette(GpuJoint *out, const Mesh &mesh, std::span<const Mat4> joints) {
        for (std::size_t j = 0; j < joints.size(); j++) {
            const Mat4 skin = Multiply(joints[j], mesh.inverse_binds[j]);
            GpuJoint  &joint = out[j];
            std::memcpy(joint.skin, skin.data(), sizeof(joint.skin));
            const auto  cross = [](const Vec3 &u, const Vec3 &v) { return Vec3{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x}; };
            const Vec3  a = {skin[0], skin[1], skin[2]};
            const Vec3  b = {skin[4], skin[5], skin[6]};
            const Vec3  c = {skin[8], skin[9], skin[10]};
            const Vec3  bc = cross(b, c);
            const Vec3  ca = cross(c, a);
            const Vec3  ab = cross(a, b);
            const float determinant = a.x * bc.x + a.y * bc.y + a.z * bc.z;
            // A joint flattened to nothing turns normals as it turns points; the shader normalises them after.
            const float scale = std::fabs(determinant) > 1e-12f ? 1.0f / determinant : 1.0f;
            const std::array<Vec3, 3> columns = std::fabs(determinant) > 1e-12f ? std::array<Vec3, 3>{bc, ca, ab} : std::array<Vec3, 3>{a, b, c};
            for (std::size_t k = 0; k < 3; k++) {
                joint.normal[k][0] = columns[k].x * scale;
                joint.normal[k][1] = columns[k].y * scale;
                joint.normal[k][2] = columns[k].z * scale;
                joint.normal[k][3] = 0.0f;
            }
        }
    }

    // Poses a skinned mesh into one of its vertex buffers, in its place among the frame's commands. seen: as PlaceInBuffer's.
    void Skin(const Mesh &mesh, VkBuffer target, std::span<const Mat4> joints, std::span<const MorphWeight> morphs, bool seen = true) {
        Frame             &frame = frames_[frame_index_];
        const VkDeviceSize bytes = joints.size() * sizeof(GpuJoint);
        const VkDeviceSize offset = (uploads_used_ + kStorageAlignment - 1) & ~(kStorageAlignment - 1);
        VkBuffer           palette = frame.uploads.buffer;
        VkDeviceSize       at = offset;
        GpuJoint          *out = nullptr;
        if (offset + bytes + restoring_bytes_ > kUploadBytes) {
            if (moment_ != nullptr) {
                dropped_ += seen ? 1 : 0; // a frame between ticks can go without, since the mesh keeps the tick's own pose
                return;
            }
            const Buffer staging = gpu_.MakeBuffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
            frame.retired_buffers.push_back(staging);
            palette = staging.buffer;
            at = 0;
            out = static_cast<GpuJoint *>(staging.mapped);
        } else {
            out = reinterpret_cast<GpuJoint *>(static_cast<std::uint8_t *>(frame.uploads.mapped) + offset);
            uploads_used_ = offset + bytes;
        }
        WritePalette(out, mesh, joints);
        Recording([&](VkCommandBuffer commands) { RecordSkin(commands, mesh, target, palette, at, bytes, morphs); });
    }

    void RecordSkin(VkCommandBuffer commands, const Mesh &mesh, VkBuffer target, VkBuffer palette, VkDeviceSize offset, VkDeviceSize bytes,
                    std::span<const MorphWeight> morphs) const {
        // What drew from or copied the target before this has finished with it.
        VkMemoryBarrier2 before = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
        before.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        before.srcAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        before.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        before.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
        VkDependencyInfo dependency = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dependency.memoryBarrierCount = 1;
        dependency.pMemoryBarriers = &before;
        vkCmdPipelineBarrier2(commands, &dependency);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_.Skin());
        const VkDeviceSize                          vertex_bytes = std::max<VkDeviceSize>(mesh.vertex_count * sizeof(GpuVertex3D), 16);
        // A mesh without targets binds its rest in their place, never read: no weights are given.
        const VkBuffer                              targets = mesh.targets.buffer != VK_NULL_HANDLE ? mesh.targets.buffer : mesh.rest.buffer;
        const std::array<VkDescriptorBufferInfo, 5> buffers = {VkDescriptorBufferInfo{mesh.rest.buffer, 0, vertex_bytes},
                                                               VkDescriptorBufferInfo{mesh.influences.buffer, 0, VK_WHOLE_SIZE},
                                                               VkDescriptorBufferInfo{palette, offset, bytes}, VkDescriptorBufferInfo{target, 0, vertex_bytes},
                                                               VkDescriptorBufferInfo{targets, 0, VK_WHOLE_SIZE}};
        std::array<VkWriteDescriptorSet, 5> writes = {};
        for (std::uint32_t i = 0; i < writes.size(); i++) {
            writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[i].dstBinding = i;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[i].pBufferInfo = &buffers[i];
        }
        pipelines_.PushDescriptors()(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_.SkinLayout(), 0, static_cast<std::uint32_t>(writes.size()), writes.data());
        SkinConstants constants;
        constants.vertex_count = static_cast<std::uint32_t>(mesh.vertex_count);
        for (const MorphWeight &morph : morphs) {
            if (mesh.target_count != 0 && morph.target < mesh.target_count && constants.morph_count < std::size(constants.morph_targets) && morph.weight != 0.0f) {
                constants.morph_targets[constants.morph_count] = morph.target;
                constants.morph_weights[constants.morph_count] = morph.weight;
                constants.morph_count++;
            }
        }
        vkCmdPushConstants(commands, pipelines_.SkinLayout(), VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), &constants);
        vkCmdDispatch(commands, (constants.vertex_count + 63) / 64, 1, 1);
        CopiesDone(commands);
    }

    // With motion: keeps where the mesh holds this pose as drawn, and puts where the frame shown before had it, at the same place in the frame, in the
    // mesh's previous positions, so that what's drawn between here and the next pose finds both.
    void PlacePrevious(const Tick::MeshUpdateRecord &update, std::size_t index, std::span<const Vertex3D> vertices) {
        Mesh &mesh = meshes_.at(update.mesh);
        KeepPrevious(mesh);
        mesh.fresh = 2;
        History &now = history_[history_now_];
        now.pose_first[index] = static_cast<std::uint32_t>(now.positions.size());
        now.pose_count[index] = static_cast<std::uint32_t>(vertices.size());
        for (const Vertex3D &vertex : vertices) {
            now.positions.push_back(vertex.position);
        }
        const History     &before = history_[history_now_ ^ 1];
        const std::int32_t earlier = Earlier(link_.poses, index);
        earlier_pose_.assign(vertices.begin(), vertices.end());
        if (earlier >= 0 && static_cast<std::size_t>(earlier) < before.pose_count.size() && before.pose_count[static_cast<std::size_t>(earlier)] == vertices.size()) {
            const Vec3 *was = before.positions.data() + before.pose_first[static_cast<std::size_t>(earlier)];
            for (std::size_t i = 0; i < earlier_pose_.size(); i++) {
                earlier_pose_[i].position = was[i];
            }
        }
        PlaceInBuffer(mesh.previous.buffer, update.first, earlier_pose_, false);
    }

    // At the end of a frame that counts: what each posed mesh holds as the frame ends is where the next frame finds it was, for whatever's drawn before
    // its next pose (or with none, a pose that stopped).
    // Only meshes posed this frame or the one before: one posed long ago has stood since, as its previous positions already say.
    void KeepPoses() {
        std::vector<Mesh *> fresh;
        for (auto &[id, mesh] : meshes_) {
            if (mesh.previous.buffer != VK_NULL_HANDLE && mesh.fresh > 0) {
                mesh.fresh--;
                fresh.push_back(&mesh);
            }
        }
        if (fresh.empty()) {
            return;
        }
        Recording([&](VkCommandBuffer commands) {
            for (const Mesh *mesh : fresh) {
                const VkBufferCopy whole = {0, 0, std::max<VkDeviceSize>(mesh->vertex_count * sizeof(GpuVertex3D), 16)};
                vkCmdCopyBuffer(commands, mesh->vertices.buffer, mesh->previous.buffer, 1, &whole);
            }
            CopiesDone(commands);
        });
    }

    // Draws already played, and the tick still on the GPU, read this mesh as it was: a copy takes its place among them.
    // Every write marks it: a tick played unseen, or restored, moves it just as surely as a frame that counts.
    void PlaceInMesh(const Tick::MeshUpdateRecord &update, std::span<const Vertex3D> vertices) {
        Mesh &mesh = meshes_.at(update.mesh);
        mesh.fresh = 2;
        PlaceInBuffer(mesh.vertices.buffer, update.first, vertices);
    }

    // seen: what's written shows, so going without it is a dropped draw; motion alone isn't.
    void PlaceInBuffer(VkBuffer mesh, std::uint32_t first, std::span<const Vertex3D> vertices, bool seen = true) {
        Frame             &frame = frames_[frame_index_];
        const VkDeviceSize bytes = vertices.size() * sizeof(GpuVertex3D);
        if (uploads_used_ + bytes + restoring_bytes_ > kUploadBytes) {
            if (moment_ != nullptr) {
                dropped_ += seen ? 1 : 0; // a frame between ticks can go without, since the mesh keeps the tick's own pose
                return;
            }
            // Lost here, the mesh would stay wrong until something happened to write it again.
            const Buffer staging = gpu_.MakeBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
            frame.retired_buffers.push_back(staging);
            WriteVertices(static_cast<GpuVertex3D *>(staging.mapped), vertices);
            const VkBufferCopy copy = {0, first * sizeof(GpuVertex3D), bytes};
            Recording([&](VkCommandBuffer commands) {
                vkCmdCopyBuffer(commands, staging.buffer, mesh, 1, &copy);
                CopiesDone(commands);
            });
            return;
        }
        WriteVertices(reinterpret_cast<GpuVertex3D *>(static_cast<std::uint8_t *>(frame.uploads.mapped) + uploads_used_), vertices);
        const VkBufferCopy copy = {uploads_used_, first * sizeof(GpuVertex3D), bytes};
        uploads_used_ = (uploads_used_ + bytes + 15) & ~VkDeviceSize{15};
        Recording([&](VkCommandBuffer commands) {
            vkCmdCopyBuffer(commands, frame.uploads.buffer, mesh, 1, &copy);
            CopiesDone(commands);
        });
    }

    // Meshes hold the tick's own pose again for whoever draws them next.
    void RestorePoses(const Tick &tick) {
        if (!Moving()) {
            return;
        }
        restoring_bytes_ = 0;
        for (std::size_t i = 0; i < tick.mesh_updates.size(); i++) {
            if (NeedsRestoring(i)) {
                const Tick::MeshUpdateRecord &update = tick.mesh_updates[i];
                if (update.Posed()) {
                    Mesh &mesh = meshes_.at(update.mesh);
                    mesh.fresh = 2;
                    Skin(mesh, mesh.vertices.buffer, tick.Joints(update), tick.Morphs(update));
                } else {
                    PlaceInMesh(update, tick.Vertices(update.first_vertex, update.vertex_count));
                }
            }
        }
    }

    void Run(const Tick &, const Tick::UpdateTexture &step) {
        if (moment_ != nullptr) {
            return;
        }
        const VkBuffer pixels = frames_[frame_index_].pixels.buffer;
        const Image   &image = textures_.at(step.texture);
        Recording([&](VkCommandBuffer commands) { UploadTexture(commands, image, step.level, step.rect, pixels, step.first_byte); });
        linear_held_.erase(step.texture); // the game's art, in the display's encoding
        if (image.auto_mips && step.level == 0) {
            mips_stale_[image.image] = image;
        }
    }

    void Run(const Tick &, const Tick::Blit &step) {
        // Onto the screen or from it, the flames given before it first: before the kinds of the two sides are matched below, which the screen's
        // return to light would undo.
        if (step.to == TextureId::None || step.from == TextureId::None) {
            FlushFlames();
        }
        if (moment_ != nullptr && step.to != TextureId::None) {
            // What came from the frame is taken again from this frame; what came from anywhere else already stands where the tick put it, unless
            // the tick was played lean and left its target to the frames shown (PlaysLean).
            const bool left_to_frames = newest_lean_ && std::ranges::binary_search(skipped_, step.to);
            if (step.from != TextureId::None && !TwinActive(step.from) && !TwinActive(step.to) && !left_to_frames) {
                return;
            }
            ActivateTwin(step.to, true);
            NoteOfScreen(step.to, step.from == TextureId::None || OfScreen(step.from));
        }
        // A copy keeps to one kind: the side that differs is converted first, exactly, as only the screen's finish tone-maps. An 8-bit texture only ever
        // takes the display's encoding, which linear light would band in. Water copies part of the screen into its surface every frame; the depth of
        // field copies from the screen while it holds the encoding (EnterEncoding).
        const auto holds_linear = [&](TextureId id) { return id == TextureId::None ? ScreenLinear() : linear_held_.contains(id); };
        const bool from_linear = holds_linear(step.from);
        if (step.to == TextureId::None ? from_linear != ScreenLinear() : !Current(step.to).surface && from_linear) {
            // Onto the screen of the other kind, or linear light into a texture: whichever of the two is linear goes to the encoding.
            if (step.from == TextureId::None || step.to == TextureId::None) {
                EnterEncoding();
            }
            if (step.from != TextureId::None && linear_held_.contains(step.from)) {
                PauseRendering();
                Convert(Current(step.from), false);
                linear_held_.erase(step.from);
            }
        } else if (step.to != TextureId::None && Current(step.to).surface && !WholeOf(step) && from_linear != linear_held_.contains(step.to)) {
            // Into part of a surface of the other kind: the surface takes the copy's.
            PauseRendering();
            Convert(Current(step.to), from_linear);
            NoteHeld(step.to, from_linear);
        }
        if (step.to == TextureId::None) {
            LayInterface(); // what's copied onto the screen covers the interface drawn before it, as it always did
        } else if (step.from == TextureId::None) {
            LayInterfaceToRead();
        }
        const Image &from = step.from == TextureId::None ? Screen() : Current(step.from);
        const Image &to = step.to == TextureId::None ? Screen() : Current(step.to);
        Copy(from, step.from_rect, to, step.to_rect, ToFilter(step.filter));
        if (step.to != TextureId::None) {
            NoteHeld(step.to, holds_linear(step.from));
        }
    }

    void Run(const Tick &, const Tick::GrabScreen &step) {
        if (moment_ != nullptr) {
            ActivateTwin(step.surface, false);
            NoteOfScreen(step.surface, true);
        }
        LayInterfaceToRead();
        NoteHeld(step.surface, ScreenLinear());
        const Image &image = Current(step.surface);
        Copy(Screen(), {0, 0, Screen().logical_width, Screen().logical_height}, image, {0, 0, image.logical_width, image.logical_height}, VK_FILTER_LINEAR);
    }

    void Run(const Tick &tick, const Tick::ReadDepth &step) {
        if ((moment_ != nullptr || screen_only_) && depth_owed_ != tick.serial) {
            return; // a tick's question is asked once: the first time it's played, or played lean, in the first frame of its screen
        }
        Frame          &frame = frames_[frame_index_];
        const PixelRect area = TouchedPixels(target_, step.area);
        const std::int32_t width = std::min<std::int32_t>(area.right - area.left, kDepthReadSide);
        const std::int32_t height = std::min<std::int32_t>(area.bottom - area.top, kDepthReadSide);
        if (width <= 0 || height <= 0) {
            return;
        }
        if (frame.depth_reads.buffer == VK_NULL_HANDLE) {
            frame.depth_reads = gpu_.MakeBuffer(static_cast<VkDeviceSize>(kDepthReads) * kDepthReadBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, Gpu::Placement::Readback);
        }
        PauseRendering();
        constexpr VkImageLayout kAttachment = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        Barrier(frame.commands, depth_image_, kAttachment, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                VK_ACCESS_2_TRANSFER_READ_BIT, 1, kDepthAspects);
        VkBufferImageCopy copy = {};
        copy.bufferOffset = static_cast<VkDeviceSize>(step.slot) * kDepthReadBytes;
        copy.imageSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
        // A larger area than's kept is judged by its middle.
        copy.imageOffset = {(area.left + area.right - width) / 2, (area.top + area.bottom - height) / 2, 0};
        copy.imageExtent = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
        vkCmdCopyImageToBuffer(frame.commands, depth_image_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, frame.depth_reads.buffer, 1, &copy);
        CopiesDone(frame.commands, VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
        Barrier(frame.commands, depth_image_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, kAttachment, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, 1, kDepthAspects);
        frame.depth_waiting.push_back({step.slot, static_cast<std::uint32_t>(width * height)});
    }

    // The depth aspect copies out as floats.
    void CollectDepthReads(Frame &frame) {
        if (!frame.depth_waiting.empty()) {
            gpu_.Invalidate(frame.depth_reads); // Readback memory is cached, and needn't be coherent
        }
        for (const DepthRead &read : frame.depth_waiting) {
            const auto *values = reinterpret_cast<const float *>(static_cast<const std::uint8_t *>(frame.depth_reads.mapped) + static_cast<std::size_t>(read.slot) * kDepthReadBytes);
            const float farthest = *std::ranges::min_element(std::span(values, read.texels));
            const std::scoped_lock answers(depth_lock_);
            depth_results_[read.slot] = farthest;
        }
        frame.depth_waiting.clear();
    }

    void Run(const Tick &, const Tick::CopySceneDepth &step) {
        const Image &target = Drawing();
        Frame       &frame = frames_[frame_index_];
        PauseRendering();
        const auto move = [&](VkImage image, VkImageLayout from, VkImageLayout to) {
            Barrier(frame.commands, image, from, to, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                    VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, 1, kDepthAspects);
        };
        constexpr VkImageLayout kAttachment = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        const PixelRect         area = PlaceRect(target_, step.source);
        VkImageBlit             blit = {};
        blit.srcSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
        blit.srcOffsets[0] = {area.left, area.top, 0};
        blit.srcOffsets[1] = {area.right, area.bottom, 1};
        blit.dstSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
        blit.dstOffsets[1] = {static_cast<std::int32_t>(target.width), static_cast<std::int32_t>(target.height), 1};
        move(depth_image_, kAttachment, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        move(target.depth, kAttachment, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        vkCmdBlitImage(frame.commands, depth_image_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target.depth, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);
        move(depth_image_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, kAttachment);
        move(target.depth, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, kAttachment);
    }

    static void UploadTexture(VkCommandBuffer commands, const Image &image, std::uint32_t level, const TexelRect &rect, VkBuffer source, VkDeviceSize offset) {
        Barrier(commands, image.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                VK_ACCESS_2_SHADER_READ_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, image.levels);
        VkBufferImageCopy copy = {};
        copy.bufferOffset = offset;
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
        copy.imageOffset = {static_cast<std::int32_t>(rect.x), static_cast<std::int32_t>(rect.y), 0};
        copy.imageExtent = {rect.width, rect.height, 1};
        vkCmdCopyBufferToImage(commands, source, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        Barrier(commands, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT, image.levels);
    }

    // Texture updates have a buffer of their own, sized to the tick: the uploads can't spill, so nothing else may use them up.
    void StagePixels(Frame &frame, std::span<const std::uint8_t> pixels) {
        const VkDeviceSize bytes = pixels.size();
        if (frame.pixels_size < bytes || (frame.pixels_size > Tick::kKeptPixelBytes && bytes <= Tick::kKeptPixelBytes)) {
            if (frame.pixels.buffer != VK_NULL_HANDLE) {
                gpu_.DestroyBuffer(frame.pixels);
            }
            frame.pixels_size = 0;
            if (bytes != 0) {
                frame.pixels = gpu_.MakeBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
                frame.pixels_size = bytes;
            }
        }
        if (bytes != 0) {
            std::memcpy(frame.pixels.mapped, pixels.data(), pixels.size());
        }
    }

    // A wait the render thread makes outside any recording, with gpu_lock_ let go so that the game's thread can get on. Only what a wait needs alone can go in it: the swapchain's only
    // ever touched on this thread, a frame's fence and semaphores too, and the queue has Gpu::Present. Elsewhere there's no one to let in, and the lock isn't this thread's to let go.
    template <typename Wait>
    auto WithoutGpuLock(Wait wait) {
        if (!t_render_thread) {
            return wait();
        }
        struct Regained {
            VulkanRenderer *renderer;
            double          started;
            ~Regained() {
                renderer->gpu_lock_.lock();
                renderer->lock_free_ += Now() - started; // getting it back counts: that's the game's thread at work, not this one
            }
        };
        gpu_lock_.unlock();
        const Regained regained = {this, Now()};
        return wait();
    }

    bool Acquire(Frame &frame, VkResult *result) {
        // Paced, a window that gives nothing back mustn't stop ticks being played.
        const std::uint64_t wait = !host_.paced ? UINT64_MAX : gpu_.CanWaitForPresent() ? kAcquireWait : kAcquireWaitForPace;
        *result = WithoutGpuLock([&] { return vkAcquireNextImageKHR(gpu_.Device(), gpu_.Swapchain(), wait, frame.acquired, VK_NULL_HANDLE, &image_index_); });
        return *result != VK_TIMEOUT && *result != VK_NOT_READY;
    }

    void NoteNewSwapchain() {
        presented_before_swapchain_ = present_id_;
        last_seen_ = 0.0;
        schedule_.Forget();
        shown_frames_.clear();
        reports_awaited_ = 0;
        first_timed_frame_ = 0.0;
        // It may time frames on another clock.
        present_clock_known_ = false;
        next_clock_reading_ = 0.0;
    }

    // False if there's nothing to show on just now: a minimised window, or one that gave nothing back in time.
    bool AcquireImage(Frame &frame) {
        const double asked = Now();
        const bool   acquired = AcquireImageNow(frame);
        frame.acquire_wait = Now() - asked; // a new swapchain made meanwhile counts as the window's too
        return acquired;
    }

    bool AcquireImageNow(Frame &frame) {
        for (int attempt = 0; attempt < 2; attempt++) {
            if (!gpu_.CanShow()) {
                gpu_.CreateSwapchain(); // it may be back
                NoteNewSwapchain();
                if (!gpu_.CanShow()) {
                    return false;
                }
            }
            VkResult result = VK_SUCCESS;
            if (!Acquire(frame, &result)) {
                return false;
            }
            if (result != VK_ERROR_OUT_OF_DATE_KHR) {
                if (result != VK_SUBOPTIMAL_KHR) {
                    Check(result, "vkAcquireNextImageKHR");
                }
                return true;
            }
            gpu_.CreateSwapchain();
            NoteNewSwapchain();
        }
        return false;
    }

    void ReclaimFrame(Frame &frame) {
        if (frame_unfinished_) {
            // Its fence would never signal, and its semaphore can't be used again.
            throw std::runtime_error("a frame failed before reaching the GPU, and the renderer can't go on");
        }
        double fence_wait = 0.0;
        Check(WithoutGpuLock([&] {
                  const double   asked = Now();
                  const VkResult result = vkWaitForFences(gpu_.Device(), 1, &frame.done, VK_TRUE, UINT64_MAX);
                  fence_wait = Now() - asked; // the GPU's, not the lock's after it
                  return result;
              }),
              "vkWaitForFences");
        CollectDepthReads(frame);
        CollectShelter(frame);
        CollectGrassCount(frame);
        CollectGpuTimes(frame);
        frame.fence_wait = fence_wait; // the GPU still busy with what came before: this use of the frame's
        unused_images_.insert(unused_images_.end(), frame.retired.begin(), frame.retired.end());
        frame.retired.clear();
        unused_buffers_.insert(unused_buffers_.end(), frame.retired_buffers.begin(), frame.retired_buffers.end());
        frame.retired_buffers.clear();
        FreeSomeUnused();
    }

    // Begins a span of the frame's GPU time. The last three are kept for finishings: a lean playing's, and the frame's and its end.
    void Stamp(std::uint8_t span) {
        Frame &frame = frames_[frame_index_];
        // A frame a lean playing left open stamps its finishing once more.
        if (frame.timestamps == VK_NULL_HANDLE || frame.stamped >= kMostTimestamps || (span != kFinishing && frame.stamped >= kMostTimestamps - 3)) {
            return;
        }
        vkCmdWriteTimestamp2(frame.commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, frame.timestamps, frame.stamped);
        frame.spans[frame.stamped++] = span;
    }

    void TimePass(const std::optional<Pass> &pass) {
        Frame &frame = frames_[frame_index_];
        if (frame.stamped == 0 || !pass) {
            return;
        }
        const auto    span = static_cast<std::uint8_t>(*pass);
        std::uint8_t &current = frame.spans[frame.stamped - 1];
        if (current == kStarting) {
            current = span;
        } else if (current != span) {
            Stamp(span);
        }
    }

    // Once the frame's fence has signalled, so its timestamps are all there.
    void CollectGpuTimes(Frame &frame) {
        CalibrateGpuClock();
        double       began = 0.0;
        double       ended = 0.0;
        const double whole = TimeGpu(frame, &began, &ended);
        if (frame.serial != 0) {
            const std::scoped_lock times_hand(gpu_times_lock_);
            if (began > 0.0 && frame.submitted > 0.0) {
                const double queued = std::max(began - frame.submitted, 0.0) * 1000.0;
                gpu_queued_ += queued;
                gpu_queued_most_ = std::max(gpu_queued_most_, queued);
                gpu_queued_frames_++;
            }
            gpu_took_[frame.serial % gpu_took_.size()] = {.serial = frame.serial,
                                                          .present = frame.present,
                                                          .submitted = frame.submitted,
                                                          .handed = frame.handed,
                                                          .acquire_wait = frame.acquire_wait,
                                                          .fence_wait = frame.fence_wait,
                                                          .seconds = whole / 1000.0,
                                                          .ended = ended};
            gpu_newest_ = std::max(gpu_newest_, frame.serial);
        }
        frame.serial = 0;
        frame.present = 0;
    }

    // The GPU's timestamp counter beside the host's clock, every so often: read with it in one call where the driver can, a reading lying between the game's
    // own two readings around it (the same clock), or else between those two readings, standing for their middle. A reading the system interrupted for long
    // isn't taken.
    void CalibrateGpuClock() {
        if (!gpu_.ReadsGpuClock() || (gpu_clock_at_ > 0.0 && gpu_clock_age_++ % kGpuClockEvery != 0)) {
            return;
        }
        const double                         before = Now();
        const std::optional<GpuClockReading> reading = gpu_.GpuClock();
        const double                         after = Now();
        if (!reading) {
            return;
        }
        if (reading->host >= before && reading->host <= after && reading->deviation < kGpuClockReadWithin) {
            gpu_clock_at_ = reading->host;
        } else if (after - before < kGpuClockReadWithin) {
            gpu_clock_at_ = (before + after) * 0.5;
        } else {
            return;
        }
        gpu_clock_ticks_ = reading->ticks;
        gpu_clock_read_.store(true);
    }

    // A GPU timestamp on the host's clock, or 0 if the counter hasn't been read beside it.
    double GpuTimeOnHost(std::uint64_t ticks) const {
        if (gpu_clock_at_ <= 0.0) {
            return 0.0;
        }
        const std::uint32_t bits = gpu_.TimestampBits();
        const std::uint64_t valid = bits >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << bits) - 1; // the counter may wrap at its width
        std::uint64_t       apart = (ticks - gpu_clock_ticks_) & valid;
        double              sign = 1.0;
        if (apart > valid / 2) { // before the reading
            apart = (gpu_clock_ticks_ - ticks) & valid;
            sign = -1.0;
        }
        return gpu_clock_at_ + sign * static_cast<double>(apart) * static_cast<double>(gpu_.TimestampPeriod()) * 1e-9;
    }

    // The frame's GPU time in milliseconds, its passes' added to the report's, or less than 0 if it wasn't timed. Where the GPU's clock is read beside the
    // host's, when its work began and ended on the host's clock.
    double TimeGpu(Frame &frame, double *began, double *ended) {
        const std::uint32_t stamped = std::exchange(frame.stamped, 0);
        if (stamped < 2) {
            return -1.0;
        }
        std::array<std::uint64_t, kMostTimestamps> times{};
        if (vkGetQueryPoolResults(gpu_.Device(), frame.timestamps, 0, stamped, stamped * sizeof(std::uint64_t), times.data(), sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT) !=
            VK_SUCCESS) {
            return -1.0;
        }
        const std::uint32_t bits = gpu_.TimestampBits();
        const std::uint64_t valid = bits >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << bits) - 1; // the counter may wrap at its width
        const double        to_ms = static_cast<double>(gpu_.TimestampPeriod()) / 1e6;
        const auto          between = [&](std::uint32_t from, std::uint32_t to) { return static_cast<double>((times[to] - times[from]) & valid) * to_ms; };
        const std::scoped_lock times_hand(gpu_times_lock_);
        // The frame's start counts towards its first pass, past the work before the scene; or its finishing, where nothing played named a pass.
        double start = 0.0;
        for (std::uint32_t i = 0; i + 1 < stamped; i++) {
            const std::uint8_t span = frame.spans[i];
            if (span == kStarting) {
                start += between(i, i + 1);
            } else if (span == kFinishing) {
                gpu_finish_ += between(i, i + 1) + std::exchange(start, 0.0);
            } else if (span >= kShadowsSpan) {
                gpu_before_[span - kShadowsSpan] += between(i, i + 1);
            } else if (span < gpu_pass_.size()) {
                gpu_pass_[span] += between(i, i + 1) + std::exchange(start, 0.0);
            }
        }
        gpu_finish_ += start;
        const double whole = between(0, stamped - 1);
        *began = GpuTimeOnHost(times[0]);
        *ended = GpuTimeOnHost(times[stamped - 1]);
        gpu_frames_++;
        gpu_frame_ += whole;
        gpu_worst_ = std::max(gpu_worst_, whole);
        return whole;
    }

    // Leaving a town frees thousands of meshes, each its own allocation, and while the driver frees them it holds up everything else that goes to it, the game's thread among them, for over
    // half a second. Nothing's waiting for that memory, so it goes a little at a time.
    void FreeSomeUnused() {
        const double until = Now() + kFreeingPerFrame;
        while (!unused_images_.empty() && (Now() < until || unused_images_.size() > kMostUnused)) {
            gpu_.DestroyImage(unused_images_.back());
            unused_images_.pop_back();
        }
        while (!unused_buffers_.empty() && (Now() < until || unused_buffers_.size() > kMostUnused)) {
            gpu_.DestroyBuffer(unused_buffers_.back());
            unused_buffers_.pop_back();
        }
    }

    bool BeginFrame(const Tick &tick) {
        // A lean playing's frame goes on into the next playing, one frame sent for both, so the shown frame doesn't wait on the GPU a second time.
        // Not into another lean playing (Frame::lean_objects holds one), nor one with pixels to stage over those the open frame still copies from.
        // And only where the lean playing left most of the frame's room for vertices: the playing after places the tick's immediates again.
        const bool goes_on = frame_open_ && !lean_ && (moment_ != nullptr || tick.pixels.empty()) && uploads_used_ <= kUploadBytes / 4 && vertex_used_ <= kVertexBytes / 4;
        if (!goes_on) {
            CloseOpenFrame();
        }
        frame_open_ = false; // taken before acquiring lets go of the lock, so nothing else sends it meanwhile
        Frame &frame = frames_[frame_index_];
        if (!goes_on) {
            ReclaimFrame(frame);
            TakeQualitySettings();
            // Before anything is begun, so running out of memory leaves the frame as it was.
            StagePixels(frame, moment_ == nullptr ? std::span(tick.pixels) : std::span<const std::uint8_t>{});
        }
        for (auto &[id, twin] : twins_) {
            twin.active = false;
            twin.of_screen = false;
        }
        if (showing_ && !AcquireImage(frame)) {
            if (moment_ != nullptr) {
                frame_open_ = goes_on;
                CloseOpenFrame(); // nothing to show on, perhaps for a while: what the lean playing did goes now
                return false;
            }
            showing_ = false; // a tick's first playing still has to happen
        }
        if (!goes_on) {
            frame_unfinished_ = true;
            Check(vkResetCommandBuffer(frame.commands, 0), "vkResetCommandBuffer");
            VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            Check(vkBeginCommandBuffer(frame.commands, &begin), "vkBeginCommandBuffer");
            if (frame.timestamps != VK_NULL_HANDLE) {
                vkCmdResetQueryPool(frame.commands, frame.timestamps, 0, kMostTimestamps);
            }
            vertex_used_ = 0;
            uploads_used_ = 0;
        }
        Stamp(kStarting);
        FlushFills(frame.commands, frame.retired_buffers); // meshes made since the last frame began
        for (const TextureId texture : uncleared_textures_) {
            // One made and destroyed between ticks can be retired before a frame begins, when the frames between are a picture shown again.
            const auto found = textures_.find(texture);
            if (found == textures_.end()) {
                continue;
            }
            const Image &image = found->second;
            if (image.surface) {
                ClearNewSurface(frame.commands, image);
            } else {
                ClearNewTexture(frame.commands, image);
            }
        }
        for (const TextureId texture : uncleared_depths_) {
            // A surface made this tick had its depth cleared with the rest of it just now.
            if (std::ranges::contains(uncleared_textures_, texture)) {
                continue;
            }
            if (const auto found = textures_.find(texture); found != textures_.end()) {
                ClearNewDepth(frame.commands, found->second);
            }
        }
        uncleared_depths_.clear();
        uncleared_textures_.clear();

        Barrier(frame.commands, target_.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0,
                VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
        Barrier(frame.commands, interface_.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0,
                VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT); // cleared before it's first drawn into
        BarrierDepth(frame.commands, depth_image_);
        BarrierDepth(frame.commands, interface_depth_image_); // copied from the scene's before it's first needed
        if (scaled_) {
            Barrier(frame.commands, window_.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0,
                    VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT); // the scene scaled over it all at the split
            BarrierDepth(frame.commands, window_depth_image_);
        }
        if (motion_) {
            for (const VkImage image : {motion_image_.image, reactive_image_.image}) {
                Barrier(frame.commands, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0,
                        VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT); // cleared as the screen first is
            }
        }
        drawing_to_ = TextureId::None;
        rendering_ = false;
        first_pass_ = true;
        drawing_interface_ = false;
        interface_holds_ = false;
        interface_holds_own_ = false;
        interface_clear_ = true;
        interface_depth_ready_ = false;
        scene_depth_touched_ = false;
        screen_on_interface_depth_ = false;
        split_ = false;
        window_depth_ready_ = false;
        playing_ = true;
        scene_linear_ = host_.linear;
        scene_encoded_ = false;
        scene_fog_known_ = false;
        scene_projection_known_ = false;
        // HDR leaves light past white for the output pass to ease towards the display's peak; one frame finishes all it holds one way.
        frame_hdr_ = gpu_.HasWindow() && gpu_.ImageColorSpace() != VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        EnsureRendering(); // clears the screen, whatever the tick draws to first
        return true;
    }

    void EndFrame() {
        Frame &frame = frames_[frame_index_];
        Stamp(kFinishing);
        if (lean_) {
            // Nothing was drawn on the screen: no picture to finish or keep. The screen ends as every frame leaves it. Where the tick reads the last
            // picture, its frames shown keep theirs in its place: the one before goes where they read it, as a first playing's finish does.
            if (lean_reads_last_) {
                std::swap(textures_.at(last_frame_), older_frame_);
                picture_swapped_for_ = playing_serial_;
            }
            PauseRendering();
            playing_ = false;
            last_drawn_in_one_ = false; // the screen begun again holds nothing
            Barrier(frame.commands, Screen().image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                    VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
            // Left open for the frame shown next, which goes on from here (BeginFrame); sent then, or by CloseOpenFrame.
            frame_open_ = true;
            has_picture_ = true;
            return;
        }
        FinishScene();
        if (OutputsInOne()) {
            OutputInOne(frame);
            return;
        }
        last_drawn_in_one_ = false;
        // Before the interface goes on.
        if (scaled_) {
            Split();
        } else {
            AntiAlias();
        }
        LayInterface();
        PauseRendering();
        playing_ = false;
        const Image &screen = Screen();
        finished_on_window_ = split_;
        Barrier(frame.commands, screen.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        // The finished picture stays readable for the next tick's feedback effects. A frame between ticks isn't that picture, but for a lean tick
        // reading it, whose frames shown keep theirs in its place (the last of them standing for the tick's).
        const bool keeps_shown = moment_ != nullptr && newest_lean_ && newest_reads_last_;
        if (moment_ == nullptr || keeps_shown) {
            // Swapped already where this is the screen of a lean tick that swapped it.
            if (moment_ == nullptr && std::exchange(picture_swapped_for_, 0) != playing_serial_) {
                std::swap(textures_.at(last_frame_), older_frame_);
            }
            shown_kept_picture_ = shown_kept_picture_ || keeps_shown;
            const Image &last = textures_.at(last_frame_);
            if (last.width == screen.width && last.height == screen.height) {
                VkImageCopy copy = {};
                copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                copy.extent = {screen.width, screen.height, 1};
                vkCmdCopyImage(frame.commands, screen.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, last.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
            } else {
                // Finished on the window's target: brought to the scene's size, which the effects reading it are drawn at. Linear blits of the
                // scene's format are among what Vulkan requires of every GPU.
                VkImageBlit blit = {};
                blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                blit.srcOffsets[1] = {static_cast<std::int32_t>(screen.width), static_cast<std::int32_t>(screen.height), 1};
                blit.dstOffsets[1] = {static_cast<std::int32_t>(last.width), static_cast<std::int32_t>(last.height), 1};
                vkCmdBlitImage(frame.commands, screen.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, last.image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_LINEAR);
            }
            CopiesDone(frame.commands);
        }
        // Every frame, so a picture read back is painted as one shown: after the feedback copy, which keeps the picture, and before the shown one,
        // so a repeat shows it too.
        if (host_.motion_view && motion_ && pipelines_.MotionView() != VK_NULL_HANDLE) {
            PaintMotionView(frame.commands);
        }
        if (showing_) {
            // A tick played after this draws over the target, and the refreshes until the next new picture show this one.
            has_shown_ = keep_shown_;
            if (keep_shown_) {
                Barrier(frame.commands, shown_.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                        VK_ACCESS_2_TRANSFER_WRITE_BIT);
                VkImageCopy copy = {};
                copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                copy.extent = {std::min(screen.width, shown_.width), std::min(screen.height, shown_.height), 1};
                vkCmdCopyImage(frame.commands, screen.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, shown_.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
                CopiesDone(frame.commands);
            }
            ShowOnWindow(frame, screen, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        }
        Stamp(kFinishing); // the frame's end
        SendFrame(frame);
    }

    // Whether this frame's end can go to the window in one draw (OutputInOne): a frame shown between ticks, drawn smaller than the window, which nothing
    // has split (nothing yet drawn on the window's target), whose finished picture at the window's size nothing keeps (a frame shown again, the motion
    // view). The last picture is kept at the scene's size, which the one draw makes apart (KeepPictureInOne).
    bool OutputsInOne() const {
        return host_.output_in_one && scaled_ && !split_ && (showing_ || reading_in_one_) && moment_ != nullptr && !keep_shown_ && !(host_.motion_view && motion_);
    }

    // The scene, anti-aliased, scaled into the window, the interface laid over it and the display's encoding, in the one draw that writes the window's
    // image: where the window's own target would be written whole, laid over and read whole again, three times the pixels of a large window each frame.
    void OutputInOne(Frame &frame) {
        AntiAlias();
        const bool layered = interface_holds_; // at the window's size, all of it, as the frame's end lays it after the split
        if (drawing_interface_) {
            drawing_interface_ = false;
        }
        PauseRendering();
        playing_ = false;
        CopiesDone(frame.commands); // the scene and the interface, just drawn, are read
        if (newest_lean_ && newest_reads_last_) {
            KeepPictureInOne(frame.commands, layered);
        }
        const float across = static_cast<float>(target_.width) / static_cast<float>(std::max(window_.width, 1u));
        held_layered_ = layered;
        held_sharpen_ = UpscaleSharpen(across);
        if (showing_) {
            ShowOnWindow(frame, target_, VK_IMAGE_LAYOUT_GENERAL, layered ? &interface_ : nullptr, held_sharpen_);
        }
        interface_holds_ = false;
        interface_holds_own_ = false;
        interface_clear_ = true;
        has_shown_ = false;
        finished_on_window_ = false;
        last_drawn_in_one_ = true; // no image holds the whole picture: the scene and the interface apart, until the next frame begins
        Stamp(kFinishing); // the frame's end
        SendFrame(frame);
    }

    // A frame shown of a lean tick that reads the last picture keeps its own in its place (as EndFrame's finish does), drawn in one: the scene at its own
    // size with the interface laid over it, filtered down, where the window's finished picture would have been brought back to the scene's size.
    void KeepPictureInOne(VkCommandBuffer commands, bool layered) {
        shown_kept_picture_ = true;
        const Image &last = textures_.at(last_frame_); // where it's written: frames shown read the one before (Current)
        VkImageCopy  copy = {};
        copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.extent = {std::min(target_.width, last.width), std::min(target_.height, last.height), 1};
        vkCmdCopyImage(commands, target_.image, VK_IMAGE_LAYOUT_GENERAL, last.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
        CopiesDone(commands);
        if (!layered) {
            return;
        }
        VkRenderingAttachmentInfo color = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        color.imageView = last.view;
        color.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        // The scene's depth, as the screen has it where the interface is laid at the frame's end (the composite pipeline expects one), left alone.
        VkRenderingAttachmentInfo depth = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        depth.imageView = depth_view_;
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_NONE;
        VkRenderingInfo rendering = {VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea.extent = {last.width, last.height};
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &color;
        rendering.pDepthAttachment = &depth;
        rendering.pStencilAttachment = &depth;
        vkCmdBeginRendering(commands, &rendering);
        const VkViewport viewport = {0.0f, 0.0f, static_cast<float>(last.width), static_cast<float>(last.height), 0.0f, 1.0f};
        vkCmdSetViewport(commands, 0, 1, &viewport);
        DrawInterfaceOver(commands, last.width, last.height, false);
        vkCmdEndRendering(commands);
        CopiesDone(commands);
    }

    // Anti-aliasing, of the scene alone: before the interface goes on.
    void AntiAlias() {
        Frame &frame = frames_[frame_index_];
        if (fsr_on_ && (pipelines_.FsrKeep() == VK_NULL_HANDLE || !scene_projection_known_)) {
            fsr_on_ = false; // nothing of the world drawn, nothing for FSR's history: the next frame doesn't follow this one
        }
        if (fsr_on_) {
            ResolveFsr(frame.commands);
        } else if (taa_ && pipelines_.TaaResolve() != VK_NULL_HANDLE) {
            ResolveTaa(frame.commands);
        } else if (smaa_ && pipelines_.SmaaEdges() != VK_NULL_HANDLE) {
            ResolveSmaa(frame.commands);
        }
    }

    // Before a step reads the screen (a grab, a copy from it, the depth of field): the interface held so far laid on it, as when the two were one.
    // Before the split, anything of the interface's own waits for it instead, and the step has the scene alone, so it doesn't bring the split early and
    // leave the rest of the world drawn at the window's size: it's laid over the scene at the split.
    void LayInterfaceToRead() {
        FlushFlames();
        if (scaled_ && !split_ && interface_holds_own_) {
            return;
        }
        LayInterface();
    }

    // With the picture drawn at another size than the window's: the scene finished, anti-aliased and scaled into the window's target, which is the screen
    // from here, so the interface and all after it is drawn at the window's own size. Once a frame: when the interface is first laid on the screen, when a
    // draw of the interface's class or the menus' pass first reaches it, or at the frame's end.
    void Split() {
        if (!scaled_ || split_) {
            return;
        }
        FinishScene();
        AntiAlias();
        PauseRendering();
        ScaleIntoWindow(frames_[frame_index_].commands);
        split_ = true;
    }

    // A draw on the screen of the interface's class, or in the menus' pass: drawn after the split, at the window's size. The title's own pass stays with
    // the scene, its 3D finished and lit as at 1; its interface splits.
    void SplitForPass(bool interface = false) {
        if (scaled_ && !split_ && (interface || playing_pass_ == Pass::Menu)) {
            Split();
        }
    }

    // Scaled up, a sharpen given back as far as the picture was made smaller: none at its own size, kUpscaleSharpen at half.
    static float UpscaleSharpen(float across) { return across < 1.0f ? std::min(2.0f * (1.0f - across), 1.0f) * kUpscaleSharpen : 0.0f; }

    // The scene into the window's target by the output pass's own filtering (scaled up by Catmull-Rom, or down over each pixel's footprint), its values
    // as they are: the display's encoding comes at the output.
    void ScaleIntoWindow(VkCommandBuffer commands) {
        CopiesDone(commands); // the scene, just finished, is read
        VkRenderingAttachmentInfo attachment = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        attachment.imageView = window_.view;
        attachment.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        attachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo rendering = {VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea.extent = {window_.width, window_.height};
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &attachment;
        vkCmdBeginRendering(commands, &rendering);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.Output(kSceneFormat));
        const VkViewport viewport = {0.0f, 0.0f, static_cast<float>(window_.width), static_cast<float>(window_.height), 0.0f, 1.0f};
        const VkRect2D   scissor = {{0, 0}, {window_.width, window_.height}};
        vkCmdSetViewport(commands, 0, 1, &viewport);
        vkCmdSetScissor(commands, 0, 1, &scissor);
        Material smooth;
        smooth.filter = Filter::Linear;
        smooth.wrap_u = smooth.wrap_v = Wrap::Clamp;
        const VkDescriptorImageInfo image = {pipelines_.SamplerFor(smooth), target_.view, VK_IMAGE_LAYOUT_GENERAL};
        std::array<VkWriteDescriptorSet, 2> writes = {};
        for (std::size_t i = 0; i < writes.size(); i++) {
            writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[i].dstBinding = i == 0 ? 0 : 3; // no layer laid here (OutputConstants::layered 0), but the shader names one
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[i].pImageInfo = &image;
        }
        pipelines_.PushDescriptors()(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.Layout(), 0, static_cast<std::uint32_t>(writes.size()), writes.data());
        const float           across = static_cast<float>(target_.width) / static_cast<float>(window_.width);
        const OutputConstants constants = {.footprint = {across, static_cast<float>(target_.height) / static_cast<float>(window_.height)}, .upscale_sharpen = UpscaleSharpen(across)};
        vkCmdPushConstants(commands, pipelines_.Layout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(constants), &constants);
        vkCmdDraw(commands, 3, 1, 0, 0);
        vkCmdEndRendering(commands);
        CopiesDone(commands); // what's drawn next goes over it
    }

    // A depth of the window's size made what the scene's depth holds, each pixel the texel under its middle: blitted, depth and stencil both, so the
    // shadow volumes' marks come across; where depth can't be blitted, drawn from the depth read as a texture, the stencil cleared; where neither, or
    // while the scene's depth is the frame's clear, only cleared.
    void CarryDepth(VkImage image, VkImageView view, std::uint32_t width, std::uint32_t height) {
        PauseRendering();
        const VkCommandBuffer   commands = frames_[frame_index_].commands;
        constexpr VkImageLayout kAttachment = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        constexpr VkImageLayout kReading = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        if (scene_depth_touched_ && gpu_.CanBlitDepth()) {
            Barrier(commands, depth_image_, kAttachment, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, 1, kDepthAspects);
            Barrier(commands, image, kAttachment, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                    VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, 1, kDepthAspects);
            std::array<VkImageBlit, 2> blits = {};
            for (std::size_t i = 0; i < blits.size(); i++) {
                const VkImageAspectFlags aspect = i == 0 ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_STENCIL_BIT;
                blits[i].srcSubresource = {aspect, 0, 0, 1};
                blits[i].dstSubresource = {aspect, 0, 0, 1};
                blits[i].srcOffsets[1] = {static_cast<std::int32_t>(target_width_), static_cast<std::int32_t>(target_height_), 1};
                blits[i].dstOffsets[1] = {static_cast<std::int32_t>(width), static_cast<std::int32_t>(height), 1};
            }
            vkCmdBlitImage(commands, depth_image_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<std::uint32_t>(blits.size()),
                           blits.data(), VK_FILTER_NEAREST);
            Barrier(commands, depth_image_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, kAttachment, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                    VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, 1, kDepthAspects);
            Barrier(commands, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, kAttachment, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, 1, kDepthAspects);
            return;
        }
        const bool carry = scene_depth_touched_ && depth_read_view_ != VK_NULL_HANDLE && pipelines_.DepthCopy() != VK_NULL_HANDLE;
        if (carry) {
            Barrier(commands, depth_image_, kAttachment, kReading, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, 1, kDepthAspects);
        }
        VkRenderingAttachmentInfo depth = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        depth.imageView = view;
        depth.imageLayout = kAttachment;
        depth.loadOp = carry ? VK_ATTACHMENT_LOAD_OP_DONT_CARE : VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depth.clearValue.depthStencil = kFrameDepthClear;
        VkRenderingAttachmentInfo stencil = depth;
        stencil.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        VkRenderingInfo rendering = {VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea.extent = {width, height};
        rendering.layerCount = 1;
        rendering.pDepthAttachment = &depth;
        rendering.pStencilAttachment = &stencil;
        vkCmdBeginRendering(commands, &rendering);
        if (carry) {
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.DepthCopy());
            const VkViewport viewport = {0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
            const VkRect2D   scissor = {{0, 0}, {width, height}};
            vkCmdSetViewport(commands, 0, 1, &viewport);
            vkCmdSetScissor(commands, 0, 1, &scissor);
            Material point;
            point.filter = Filter::Nearest;
            point.wrap_u = point.wrap_v = Wrap::Clamp;
            const VkDescriptorImageInfo read = {pipelines_.SamplerFor(point), depth_read_view_, kReading};
            VkWriteDescriptorSet        write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            write.pImageInfo = &read;
            pipelines_.PushDescriptors()(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.FullFrameLayout(), 0, 1, &write);
            vkCmdDraw(commands, 3, 1, 0, 0);
        }
        vkCmdEndRendering(commands);
        if (carry) {
            Barrier(commands, depth_image_, kReading, kAttachment, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                    VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, 1, kDepthAspects);
        }
        Barrier(commands, image, kAttachment, kAttachment, VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, 1, kDepthAspects);
    }

    // After the split, a draw on the screen that tests or changes depth needs the window's depth to hold the scene's first.
    void EnsureWindowDepth() {
        if (!split_ || window_depth_ready_) {
            return;
        }
        CarryDepth(window_depth_image_, window_depth_view_, window_.width, window_.height);
        window_depth_ready_ = true;
    }

    // TAA: the screen as drawn folded into the history along its motion, into the next history, then sharpened from there back onto the screen.
    void ResolveTaa(VkCommandBuffer commands) {
        PauseRendering();
        CopiesDone(commands); // the screen, motion and reactive, just drawn, are read
        EnsureHistory(commands);
        const Image &earlier = taa_history_[taa_now_ ^ 1];
        const Image &next = taa_history_[taa_now_];
        const bool   depth = depth_read_view_ != VK_NULL_HANDLE;
        constexpr VkImageLayout kAttachment = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        constexpr VkImageLayout kReading = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        if (depth) {
            Barrier(commands, depth_image_, kAttachment, kReading, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, 1, kDepthAspects);
        }
        Material point;
        point.filter = Filter::Nearest;
        point.wrap_u = point.wrap_v = Wrap::Clamp;
        Material smooth = point;
        smooth.filter = Filter::Linear;
        const VkSampler nearest = pipelines_.SamplerFor(point);
        // Without depth, reactive stands in where depth would be bound: it isn't read.
        const std::array<VkDescriptorImageInfo, kFullFrameImages> resolve_reads = {{
            {pipelines_.SamplerFor(smooth), target_.view, VK_IMAGE_LAYOUT_GENERAL},
            {pipelines_.SamplerFor(smooth), earlier.view, VK_IMAGE_LAYOUT_GENERAL},
            {nearest, motion_image_.view, VK_IMAGE_LAYOUT_GENERAL},
            {nearest, reactive_image_.view, VK_IMAGE_LAYOUT_GENERAL},
            depth ? VkDescriptorImageInfo{nearest, depth_read_view_, kReading} : VkDescriptorImageInfo{nearest, reactive_image_.view, VK_IMAGE_LAYOUT_GENERAL},
        }};
        const ResolveConstants resolve = {.restart = Continues(AntiAliasing::Taa) ? 0.0f : 1.0f, .use_depth = depth ? 1.0f : 0.0f, .jitter = {jitter_[0] * 0.5f, jitter_[1] * 0.5f}};
        FullFramePass(commands, next, pipelines_.TaaResolve(), resolve_reads, &resolve, sizeof(resolve));
        if (depth) {
            Barrier(commands, depth_image_, kReading, kAttachment, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                    VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, 1, kDepthAspects);
        }
        const std::array<VkDescriptorImageInfo, 2> sharpen_reads = {{
            {nearest, next.view, VK_IMAGE_LAYOUT_GENERAL},
            {nearest, reactive_image_.view, VK_IMAGE_LAYOUT_GENERAL},
        }};
        const SharpenConstants sharpen = {.strength = kTaaSharpness};
        FullFramePass(commands, target_, pipelines_.TaaSharpen(), sharpen_reads, &sharpen, sizeof(sharpen));
    }

    // FSR: the screen as drawn, its depth, motion and reactive, through FSR's passes, which keep their own history; what they give back laid over
    // the screen.
    void ResolveFsr(VkCommandBuffer commands) {
        PauseRendering();
        CopiesDone(commands); // the screen, motion, reactive and depth, just drawn, are read
        if (fsr_output_.image == VK_NULL_HANDLE) {
            fsr_output_ = gpu_.MakeImage(target_width_, target_height_, 1, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, kSceneFormat);
            Barrier(commands, fsr_output_.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                    VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
        }
        constexpr VkImageLayout kAttachment = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        constexpr VkImageLayout kReading = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        Barrier(commands, depth_image_, kAttachment, kReading, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, 1, kDepthAspects);
        const double now = Now();
        const double since = fsr_last_ > 0.0 ? now - fsr_last_ : 0.0;
        fsr_last_ = now;
        Fsr::Frame frame = {
            .commands = commands,
            .width = target_width_,
            .height = target_height_,
            .color = {target_.view, VK_IMAGE_LAYOUT_GENERAL},
            .depth = {depth_read_view_, kReading},
            .motion = {motion_image_.view, VK_IMAGE_LAYOUT_GENERAL},
            .reactive = {reactive_image_.view, VK_IMAGE_LAYOUT_GENERAL},
            .output = fsr_output_.view,
            // The jitter in clip space, as pixels: clip's x and y run as the picture's, right and down.
            .jitter = {jitter_[0] * 0.5f * static_cast<float>(target_width_), jitter_[1] * 0.5f * static_cast<float>(target_height_)},
            .metres_per_unit = host_.world_units_per_metre > 0.0f ? 1.0f / host_.world_units_per_metre : 1.0f,
            .restart = !Continues(AntiAliasing::Fsr),
            .hdr = frame_hdr_,
            .seconds = static_cast<float>(since),
            .sharpness = kFsrSharpness,
        };
        std::ranges::copy(scene_projection_, frame.projection.begin());
        fsr_.Run(frame);
        Barrier(commands, depth_image_, kReading, kAttachment, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, 1, kDepthAspects);
        // Fsr::Run's last barrier makes its output readable here; the screen was last read by its passes.
        Material point;
        point.filter = Filter::Nearest;
        point.wrap_u = point.wrap_v = Wrap::Clamp;
        const VkSampler                            nearest = pipelines_.SamplerFor(point);
        const std::array<VkDescriptorImageInfo, 2> keep_reads = {{
            {nearest, fsr_output_.view, VK_IMAGE_LAYOUT_GENERAL},
            {nearest, reactive_image_.view, VK_IMAGE_LAYOUT_GENERAL},
        }};
        CopiesDone(commands);
        constexpr float none = 0.0f; // it takes no constants
        FramePass(commands, target_, pipelines_.FsrKeep(), keep_reads, none, true);
    }

    // The two images TAA keeps its history in, made when first needed.
    void EnsureHistory(VkCommandBuffer commands) {
        for (Image &history : taa_history_) {
            if (history.image == VK_NULL_HANDLE) {
                history = gpu_.MakeImage(target_width_, target_height_, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, kSceneFormat);
                Barrier(commands, history.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                        VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
                history_holds_ = AntiAliasing::Off;
            }
        }
    }

    // Whether the history holds the frame this one follows, made the same way.
    bool Continues(AntiAliasing mode) const { return history_holds_ == mode && follows_ != Follows::Nothing; }

    // SMAA: edges found in the screen as drawn, how much to blend across each,
    // and the blend, onto the screen. No history, and no jitter.
    void ResolveSmaa(VkCommandBuffer commands) {
        PauseRendering();
        CopiesDone(commands); // the screen and reactive, just drawn, are read
        const auto make = [&](Image &image, VkFormat format) {
            if (image.image == VK_NULL_HANDLE) {
                image = gpu_.MakeImage(target_width_, target_height_, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, format);
                Barrier(commands, image.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                        VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
            }
        };
        make(smaa_edges_, kSmaaEdgesFormat);
        make(smaa_weights_, kSmaaWeightsFormat);
        make(smaa_result_, kSceneFormat);
        Material point;
        point.filter = Filter::Nearest;
        point.wrap_u = point.wrap_v = Wrap::Clamp;
        Material smooth = point;
        smooth.filter = Filter::Linear;
        const VkSampler nearest = pipelines_.SamplerFor(point);
        const VkSampler linear = pipelines_.SamplerFor(smooth);
        const bool      depth = depth_read_view_ != VK_NULL_HANDLE;
        constexpr VkImageLayout kAttachment = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        constexpr VkImageLayout kReading = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        SmaaConstants constants = {
            .metrics = {1.0f / static_cast<float>(target_width_),
                        1.0f / static_cast<float>(target_height_),
                        static_cast<float>(target_width_),
                        static_cast<float>(target_height_)},
            .use_depth = depth ? 1.0f : 0.0f};
        if (depth) {
            Barrier(commands, depth_image_, kAttachment, kReading, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, 1, kDepthAspects);
        }
        // Without depth, reactive stands in where depth would be bound: it isn't read.
        const VkDescriptorImageInfo depth_read = depth ? VkDescriptorImageInfo{nearest, depth_read_view_, kReading} : VkDescriptorImageInfo{nearest, reactive_image_.view, VK_IMAGE_LAYOUT_GENERAL};
        const std::array<VkDescriptorImageInfo, 3> edge_reads = {{
            {nearest, target_.view, VK_IMAGE_LAYOUT_GENERAL},
            depth_read,
            {nearest, reactive_image_.view, VK_IMAGE_LAYOUT_GENERAL},
        }};
        FullFramePass(commands, smaa_edges_, pipelines_.SmaaEdges(), edge_reads, &constants, sizeof(constants));
        const std::array<VkDescriptorImageInfo, 3> weight_reads = {{
            {linear, smaa_edges_.view, VK_IMAGE_LAYOUT_GENERAL},
            {linear, Current(smaa_area_).view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {nearest, Current(smaa_search_).view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        }};
        FullFramePass(commands, smaa_weights_, pipelines_.SmaaWeights(), weight_reads, &constants, sizeof(constants));
        const std::array<VkDescriptorImageInfo, 3> blend_reads = {{
            {linear, target_.view, VK_IMAGE_LAYOUT_GENERAL},
            {linear, smaa_weights_.view, VK_IMAGE_LAYOUT_GENERAL},
            {nearest, reactive_image_.view, VK_IMAGE_LAYOUT_GENERAL},
        }};
        ReleaseDepth(commands, depth);
        FullFramePass(commands, smaa_result_, pipelines_.SmaaBlend(), blend_reads, &constants, sizeof(constants));
        VkImageCopy copy = {};
        copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.extent = {target_width_, target_height_, 1};
        vkCmdCopyImage(commands, smaa_result_.image, VK_IMAGE_LAYOUT_GENERAL, target_.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
        CopiesDone(commands);
    }

    // The scene's depth back to being drawn against, after a full-frame pass read it.
    void ReleaseDepth(VkCommandBuffer commands, bool read) {
        if (read) {
            Barrier(commands, depth_image_, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, 1, kDepthAspects);
        }
    }

    // SMAA's tables, the reference's (third_party/smaa), as textures of four bytes a texel: the area's two channels, the search's one.
    void MakeSmaaTables() {
        std::vector<std::uint8_t> texels(static_cast<std::size_t>(AREATEX_WIDTH) * AREATEX_HEIGHT * 4, 0);
        for (std::size_t i = 0; i < static_cast<std::size_t>(AREATEX_WIDTH) * AREATEX_HEIGHT; i++) {
            texels[i * 4] = areaTexBytes[i * 2];
            texels[i * 4 + 1] = areaTexBytes[i * 2 + 1];
        }
        smaa_area_ = CreateTexture({.name = "smaa area", .width = AREATEX_WIDTH, .height = AREATEX_HEIGHT});
        UpdateTexture(smaa_area_, 0, {0, 0, AREATEX_WIDTH, AREATEX_HEIGHT}, texels);
        texels.assign(static_cast<std::size_t>(SEARCHTEX_WIDTH) * SEARCHTEX_HEIGHT * 4, 0);
        for (std::size_t i = 0; i < static_cast<std::size_t>(SEARCHTEX_WIDTH) * SEARCHTEX_HEIGHT; i++) {
            texels[i * 4] = searchTexBytes[i];
        }
        smaa_search_ = CreateTexture({.name = "smaa search", .width = SEARCHTEX_WIDTH, .height = SEARCHTEX_HEIGHT});
        UpdateTexture(smaa_search_, 0, {0, 0, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT}, texels);
    }

    // Draws one of the full-frame passes over the whole of an image, reading others: see Pipelines::FullFrameLayout.
    void FullFramePass(VkCommandBuffer commands, const Image &to, VkPipeline pipeline, std::span<const VkDescriptorImageInfo> reads, const void *constants, std::uint32_t bytes) {
        VkRenderingAttachmentInfo attachment = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        attachment.imageView = to.view;
        attachment.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        attachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; // every pixel is written
        attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo rendering = {VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea.extent = {target_width_, target_height_};
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &attachment;
        vkCmdBeginRendering(commands, &rendering);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        const VkViewport viewport = {0.0f, 0.0f, static_cast<float>(target_width_), static_cast<float>(target_height_), 0.0f, 1.0f};
        const VkRect2D   scissor = {{0, 0}, {target_width_, target_height_}};
        vkCmdSetViewport(commands, 0, 1, &viewport);
        vkCmdSetScissor(commands, 0, 1, &scissor);
        std::array<VkWriteDescriptorSet, kFullFrameImages> writes = {};
        for (std::uint32_t i = 0; i < reads.size(); i++) {
            writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[i].dstBinding = i;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[i].pImageInfo = &reads[i];
        }
        pipelines_.PushDescriptors()(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.FullFrameLayout(), 0, static_cast<std::uint32_t>(reads.size()), writes.data());
        vkCmdPushConstants(commands, pipelines_.FullFrameLayout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, bytes, constants);
        vkCmdDraw(commands, 3, 1, 0, 0);
        vkCmdEndRendering(commands);
        CopiesDone(commands); // what's next reads what was just written
    }

    // The screen, finished and waiting to be shown, painted over with its motion and reactive.
    void PaintMotionView(VkCommandBuffer commands) {
        const Image &screen = Screen();
        Barrier(commands, screen.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, 0,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        CopiesDone(commands); // motion and reactive, just drawn, are read
        VkRenderingAttachmentInfo attachment = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        attachment.imageView = screen.view;
        attachment.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        attachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo rendering = {VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea.extent = {screen.width, screen.height};
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &attachment;
        vkCmdBeginRendering(commands, &rendering);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.MotionView());
        const VkViewport viewport = {0.0f, 0.0f, static_cast<float>(screen.width), static_cast<float>(screen.height), 0.0f, 1.0f};
        const VkRect2D   scissor = {{0, 0}, {screen.width, screen.height}};
        vkCmdSetViewport(commands, 0, 1, &viewport);
        vkCmdSetScissor(commands, 0, 1, &scissor);
        Material nearest;
        nearest.filter = Filter::Nearest;
        nearest.wrap_u = nearest.wrap_v = Wrap::Clamp;
        for (const Image *image : {&motion_image_, &reactive_image_}) {
            const VkDescriptorImageInfo info = {pipelines_.SamplerFor(nearest), image->view, VK_IMAGE_LAYOUT_GENERAL};
            VkWriteDescriptorSet        write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.dstBinding = 0;
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            write.pImageInfo = &info;
            pipelines_.PushDescriptors()(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.Layout(), 0, 1, &write);
            const float reactive = image == &reactive_image_ ? 1.0f : 0.0f;
            vkCmdPushConstants(commands, pipelines_.Layout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(reactive), &reactive);
            vkCmdDraw(commands, 3, 1, 0, 0);
        }
        vkCmdEndRendering(commands);
        Barrier(commands, screen.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    }

    void ShowOnWindow(Frame &frame, const Image &picture, VkImageLayout layout, const Image *layer = nullptr, float upscale_sharpen = 0.0f) {
        const VkImage window = gpu_.Images()[image_index_];
        Barrier(frame.commands, window, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, 0,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        DrawOutput(frame.commands, picture, layout, gpu_.ImageViews()[image_index_], gpu_.ImageFormat(), gpu_.ImageColorSpace(), gpu_.Extent(), host_.paint_window, layer,
                   upscale_sharpen);
        Barrier(frame.commands, window, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, 0);
    }

    // Everything shown goes through here, and so does reading a picture back. A read is what a window of the target's size gets, in that format and colour space.
    // With a layer (the interface's target, in GENERAL, written before), it's laid over the picture first, as LayInterface lays it over the screen.
    void DrawOutput(VkCommandBuffer commands, const Image &picture, VkImageLayout layout, VkImageView to, VkFormat format, VkColorSpaceKHR space, VkExtent2D extent, bool solid = false,
                    const Image *layer = nullptr, float upscale_sharpen = 0.0f) {
        const bool move = layout != VK_IMAGE_LAYOUT_GENERAL;
        if (move) {
            Barrier(commands, picture.image, layout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        }
        VkRenderingAttachmentInfo attachment = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        attachment.imageView = to;
        attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        attachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo rendering = {VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea.extent = extent;
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &attachment;
        const VkPipeline pipeline = pipelines_.Output(format);
        vkCmdBeginRendering(commands, &rendering);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        const VkViewport viewport = {0.0f, 0.0f, static_cast<float>(extent.width), static_cast<float>(extent.height), 0.0f, 1.0f};
        const VkRect2D   scissor = {{0, 0}, extent};
        vkCmdSetViewport(commands, 0, 1, &viewport);
        vkCmdSetScissor(commands, 0, 1, &scissor);
        // At the same size each pixel is its texel exactly, which filtering could only blur by rounding.
        Material material;
        material.filter = extent.width == picture.width && extent.height == picture.height ? Filter::Nearest : Filter::Linear;
        material.wrap_u = material.wrap_v = Wrap::Clamp;
        VkDescriptorImageInfo image = {pipelines_.SamplerFor(material), picture.view, move ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL};
        Material              laid;
        laid.filter = layer != nullptr && layer->width == extent.width && layer->height == extent.height ? Filter::Nearest : Filter::Linear;
        laid.wrap_u = laid.wrap_v = Wrap::Clamp;
        const VkDescriptorImageInfo layer_image = layer != nullptr ? VkDescriptorImageInfo{pipelines_.SamplerFor(laid), layer->view, VK_IMAGE_LAYOUT_GENERAL} : image;
        std::array<VkWriteDescriptorSet, 2> writes = {};
        for (std::size_t i = 0; i < writes.size(); i++) {
            writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[i].dstBinding = i == 0 ? 0 : 3;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[i].pImageInfo = i == 0 ? &image : &layer_image;
        }
        pipelines_.PushDescriptors()(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.Layout(), 0, static_cast<std::uint32_t>(writes.size()), writes.data());
        // The only formats its noise is sized for. Float needs none.
        const float step = format == VK_FORMAT_B8G8R8A8_UNORM || format == VK_FORMAT_R8G8B8A8_UNORM                     ? 1.0f / 255.0f
                           : format == VK_FORMAT_A2B10G10R10_UNORM_PACK32 || format == VK_FORMAT_A2R10G10B10_UNORM_PACK32 ? 1.0f / 1023.0f
                                                                                                                          : 0.0f;
        const float encoding = space == VK_COLOR_SPACE_HDR10_ST2084_EXT ? 1.0f : space == VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT ? 2.0f : 0.0f;
        const HdrBrightness brightness = HeldBrightness(paper_white_.load(), peak_brightness_.load());
        OutputConstants     constants = {.step = step, .solid = solid ? 1.0f : 0.0f, .encoding = encoding, .paper_white = brightness.paper_white, .peak = brightness.peak,
                                         .footprint = {static_cast<float>(picture.width) / static_cast<float>(std::max(extent.width, 1u)),
                                                       static_cast<float>(picture.height) / static_cast<float>(std::max(extent.height, 1u))},
                                         .upscale_sharpen = upscale_sharpen,
                                         .layered = layer != nullptr ? 1.0f : 0.0f};
        PlacePatches(constants, extent, picture);
        vkCmdPushConstants(commands, pipelines_.Layout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(constants), &constants);
        vkCmdDraw(commands, 3, 1, 0, 0);
        vkCmdEndRendering(commands);
        if (move) {
            Barrier(commands, picture.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, layout, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                    VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
        }
    }

    // The patches in the output's pixels. The picture is laid out at its own size and stretched to the output, so the frame is placed on it and carried over.
    void PlacePatches(OutputConstants &constants, VkExtent2D extent, const Image &picture) {
        const std::scoped_lock patching(patches_lock_);
        const Placement        screen = ScreenPlacement(frame_, picture.width, picture.height, fit_);
        const float            across = static_cast<float>(extent.width) / static_cast<float>(std::max(picture.width, 1u));
        const float            down = static_cast<float>(extent.height) / static_cast<float>(std::max(picture.height, 1u));
        for (std::size_t i = 0; i < patches_.size(); i++) {
            const HdrPatch &patch = patches_[i];
            constants.patch_rects[i][0] = (screen.offset_x + patch.x * screen.scale_x) * across;
            constants.patch_rects[i][1] = (screen.offset_y + patch.y * screen.scale_y) * down;
            constants.patch_rects[i][2] = (screen.offset_x + (patch.x + patch.width) * screen.scale_x) * across;
            constants.patch_rects[i][3] = (screen.offset_y + (patch.y + patch.height) * screen.scale_y) * down;
            constants.patch_nits[i] = patch.nits;
        }
        constants.patch_count = static_cast<float>(patches_.size());
    }

    // Gives a refresh the picture already up, for far less than drawing it. False if the window had no image to draw on.
    bool ShowAgain() {
        CloseOpenFrame();
        Frame &frame = frames_[frame_index_];
        ReclaimFrame(frame);
        showing_ = gpu_.HasWindow();
        if (!showing_ || !AcquireImage(frame)) {
            return false;
        }
        frame_unfinished_ = true;
        Check(vkResetCommandBuffer(frame.commands, 0), "vkResetCommandBuffer");
        VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        Check(vkBeginCommandBuffer(frame.commands, &begin), "vkBeginCommandBuffer");
        ShowOnWindow(frame, shown_, VK_IMAGE_LAYOUT_GENERAL);
        SendFrame(frame);
        return true;
    }

    void SendFrame(Frame &frame) {
        Check(vkEndCommandBuffer(frame.commands), "vkEndCommandBuffer");

        VkSemaphoreSubmitInfo wait = {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        wait.semaphore = frame.acquired;
        wait.stageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT; // nothing in the frame touches the window before its last pass, whose barrier goes on from here
        VkSemaphoreSubmitInfo signal = {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        VkCommandBufferSubmitInfo commands = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
        commands.commandBuffer = frame.commands;
        VkSubmitInfo2 submit = {VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
        submit.commandBufferInfoCount = 1;
        submit.pCommandBufferInfos = &commands;
        if (showing_) {
            signal.semaphore = gpu_.Rendered()[image_index_];
            signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            submit.waitSemaphoreInfoCount = 1;
            submit.pWaitSemaphoreInfos = &wait;
            submit.signalSemaphoreInfoCount = 1;
            submit.pSignalSemaphoreInfos = &signal;
        }
        Check(vkResetFences(gpu_.Device(), 1, &frame.done), "vkResetFences");
        frame.serial = ++submit_serial_;
        frame.submitted = Now();
        Check(vkQueueSubmit2(gpu_.Queue(), 1, &submit, frame.done), "vkQueueSubmit2");
        frame.present = showing_ ? present_id_ + 1 : 0; // numbered as it's presented, below
        frame_unfinished_ = false;
        has_picture_ = true;

        if (showing_) {
            VkPresentInfoKHR present = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
            VkPresentIdKHR   timing = {VK_STRUCTURE_TYPE_PRESENT_ID_KHR};
            TimedPresent     timed;
            present_id_++;
            timing.swapchainCount = 1;
            timing.pPresentIds = &present_id_;
            if (gpu_.TimesPresents()) {
                // One free for the frame after, whatever comes back meanwhile.
                const bool report = reports_awaited_ + 1 < kPresentReports;
                reports_awaited_ += report ? 1 : 0;
                const double on_clock = aimed_at_ > 0.0 && present_clock_known_ ? (aimed_at_ - present_clock_offset_) * 1e9 : 0.0;
                first_timed_frame_ = first_timed_frame_ > 0.0 ? first_timed_frame_ : Now();
                gpu_.TimePresent(&timed, &present_id_, static_cast<std::uint64_t>(on_clock), report);
                present.pNext = &timed.timings;
            } else if (gpu_.CanWaitForPresent()) {
                present.pNext = &timing;
            }
            present.waitSemaphoreCount = 1;
            present.pWaitSemaphores = &gpu_.Rendered()[image_index_];
            present.swapchainCount = 1;
            present.pSwapchains = &gpu_.Swapchain();
            present.pImageIndices = &image_index_;
            frame.handed = Now(); // a present may wait, which is the display's doing
            const VkResult result = WithoutGpuLock([&] { return gpu_.Present(present); });
            if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) {
                gpu_.CreateSwapchain();
                NoteNewSwapchain();
            } else {
                Check(result, "vkQueuePresentKHR");
            }
        }
        frame_index_ = (frame_index_ + 1) % kFramesInFlight;
    }

    void CreateTarget() {
        target_ = gpu_.MakeImage(target_width_, target_height_, 1,
                            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                (host_.linear ? VK_IMAGE_USAGE_STORAGE_BIT : 0u), // the finish reads and writes it in place
                            kSceneFormat);
        static_cast<Placement &>(target_) = ScreenPlacement(frame_, target_width_, target_height_, fit_);
        // The interface, and all drawn after the split, at the window's own size: sharp whatever size the scene is drawn at.
        const std::uint32_t window_width = out_width_ != 0 ? out_width_ : target_width_;
        const std::uint32_t window_height = out_height_ != 0 ? out_height_ : target_height_;
        scaled_ = window_width != target_width_ || window_height != target_height_;
        interface_ = gpu_.MakeImage(window_width, window_height, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, kSceneFormat);
        static_cast<Placement &>(interface_) = ScreenPlacement(frame_, window_width, window_height, fit_);
        shown_ = gpu_.MakeImage(window_width, window_height, 1, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, kSceneFormat);
        has_shown_ = false;
        finished_on_window_ = false;
        last_drawn_in_one_ = false; // the images it held are made again
        gpu_.MakeDepth(target_width_, target_height_, &depth_image_, &depth_allocation_, &depth_view_);
        gpu_.MakeDepth(window_width, window_height, &interface_depth_image_, &interface_depth_allocation_, &interface_depth_view_);
        if (scaled_) {
            window_ = gpu_.MakeImage(window_width, window_height, 1,
                                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, kSceneFormat);
            static_cast<Placement &>(window_) = static_cast<const Placement &>(interface_);
            window_.has_alpha = target_.has_alpha;
            gpu_.MakeDepth(window_width, window_height, &window_depth_image_, &window_depth_allocation_, &window_depth_view_);
            pipelines_.PrepareOutput(kSceneFormat); // the split's scaling
        }
        if (gpu_.DepthReadable()) {
            depth_read_view_ = gpu_.DepthReadView(depth_image_); // anti-aliasing's, and the shadows' darkening by fog
        }
        // Motion's images and TAA's are made when they're first wanted.
        history_[0] = {};
        history_[1] = {}; // a new size follows nothing
    }

    void DestroyMotion() {
        if (motion_image_.image != VK_NULL_HANDLE) {
            gpu_.DestroyImage(motion_image_);
            gpu_.DestroyImage(reactive_image_);
            motion_image_ = {};
            reactive_image_ = {};
        }
        for (Image *image : {&taa_history_[0], &taa_history_[1], &fsr_output_, &smaa_edges_, &smaa_weights_, &smaa_result_, &focus_half_[0], &focus_half_[1], &haze_copy_, &bloom_[0], &bloom_[1], &bloom_[2], &bloom_[3], &bloom_[4], &bloom_[5], &bloom_[6], &bloom_[7], &glow_image_, &occlusion_depth_, &occlusion_mask_, &occlusion_raw_, &occlusion_}) {
            if (image->image != VK_NULL_HANDLE) {
                gpu_.DestroyImage(*image);
                *image = {};
            }
        }
        history_holds_ = AntiAliasing::Off;
        fsr_.Forget();
    }

    // Whether this frame's ambient occlusion is for what's drawn now: on the screen, before the split, outside the interface's target.
    bool OcclusionHere() const { return occlusion_on_ && drawing_to_ == TextureId::None && !drawing_interface_ && !split_; }

    // Whether this frame draws motion where it's drawing now: on the screen, outside the interface's own target.
    bool MotionHere() const { return motion_ && drawing_to_ == TextureId::None && !drawing_interface_ && !split_; }

    // Whether frames are to write motion: asked for, or for anti-aliasing (TAA's motion, and the reactive both read to leave the 2D alone), where the
    // pipelines were made.
    bool MotionWanted() const { return pipelines_.Motion() && (host_.motion || anti_aliasing_.load() != AntiAliasing::Off); }

    void EnsureMotionImages() {
        if (motion_image_.image != VK_NULL_HANDLE) {
            return;
        }
        const VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        motion_image_ = gpu_.MakeImage(target_width_, target_height_, 1, usage, kMotionFormat);
        reactive_image_ = gpu_.MakeImage(target_width_, target_height_, 1, usage, kReactiveFormat);
    }

    // This frame's jitter, in clip space: a new phase for a frame that counts, the last one again for one that doesn't.
    void PlaceJitter() {
      if (!taa_ && !fsr_on_) {
        jitter_ = {0.0f, 0.0f};
        return;
      }
        if (keeps_history_) {
          jitter_phase_ = jitter_phase_ % kJitterPhases + 1;
        }
        const float x = Halton(jitter_phase_, 2) - HaltonMean(2);
        const float y = Halton(jitter_phase_, 3) - HaltonMean(3);
        jitter_ = {2.0f * x / static_cast<float>(target_width_), 2.0f * y / static_cast<float>(target_height_)};
    }

    // How much of what's under a blended draw it covers, by its blend, times reactive: an alpha blend by its alpha, what adds by its colour.
    static MotionUse Covering(const Material &material, float reactive = 1.0f) {
        switch (material.blend) {
            case Blend::Alpha:
            case Blend::Darken:
                return {.role = MotionRole::Reactive, .reactive = reactive, .flags = kCoverAlpha};
            case Blend::AlphaOnly:
                return {.role = MotionRole::Keeps}; // changes no colour that's seen
            case Blend::Additive:
            case Blend::Subtractive:
                return {.role = MotionRole::Reactive, .reactive = reactive, .flags = kCoverColourByAlpha};
            case Blend::AddFixed:
                return {.role = MotionRole::Reactive, .reactive = reactive * std::min(material.blend_factor, 1.0f), .flags = kCoverColour};
            case Blend::Screen:
                return {.role = MotionRole::Reactive, .reactive = reactive, .flags = kCoverScreen}; // adds its colour and darkens by its alpha
            case Blend::Opaque:
                break;
        }
        return {.role = MotionRole::Writes, .reactive = reactive};
    }

    // 2D fixed on the screen: unjittered, so where it covers in full, it's shown as drawn (reactive 1, which only it gives).
    static MotionUse Fixed(MotionUse use) {
        use.flags |= kStill;
        return use;
    }

    MotionUse MotionFor(const Classed &classed, const Material &material, bool rebuilt = false) const {
        MotionUse use = Motion(classed, material, rebuilt);
        // Frame-covering pictures lay back what's already jittered (a grab) or stand still on the screen (the title), and the interface stays sharp.
        use.world = use.role != MotionRole::None && classed.draw_class != DrawClass::Interface && (classed.draw_class != DrawClass::Screen || classed.rule == ClassRule::IgnoresDepth);
        return use;
    }

    MotionUse Motion(const Classed &classed, const Material &material, bool rebuilt) const {
        if (!MotionHere()) {
            return {};
        }
        const Pass pass = playing_pass_.value_or(Pass::Screen);
        switch (classed.draw_class) {
            case DrawClass::Opaque:
            case DrawClass::Cutout:
                // A rebuilt shape jumps as a tick begins, which no motion can say.
                return {.role = MotionRole::Writes, .reactive = rebuilt && starts_tick_ ? 1.0f : 0.0f};
            case DrawClass::Transparent:
            case DrawClass::Effect:
                return Covering(material);
            case DrawClass::Screen:
                if (classed.rule == ClassRule::IgnoresDepth) {
                    // Something in the world drawn over whatever's there: it moves as the world does.
                    return material.blend == Blend::Opaque ? MotionUse{.role = MotionRole::Writes, .reactive = rebuilt && starts_tick_ ? 1.0f : 0.0f} : Covering(material);
                }
                // Covering the frame. Depth of field and haze lay the scene's own pixels back, blurred, and a fade darkens it all: the scene's history holds.
                if (pass == Pass::DepthOfField || pass == Pass::Fade) {
                    return {.role = MotionRole::Keeps};
                }
                // A picture over the frame stands still on the screen, unjittered, and may change on its own (the title's, the opening's and the attract
                // movie's, a menu's backdrop), which history can't follow: it's shown as drawn.
                return material.blend == Blend::Opaque ? MotionUse{.role = MotionRole::Writes, .reactive = 1.0f, .flags = kStill} : Fixed(Covering(material));
            case DrawClass::Interface:
                // To stay sharp, as anti-aliasing comes before the interface: where it covers, the history doesn't count.
                return material.blend == Blend::Opaque ? MotionUse{.role = MotionRole::Writes, .reactive = 1.0f, .flags = kStill} : Fixed(Covering(material));
            case DrawClass::Decal:
                // The sky has nothing under it that wrote motion: it says its own, which with no earlier place is the camera's turn.
                if (pass == Pass::Sky) {
                    return {.role = MotionRole::Writes, .reactive = rebuilt && starts_tick_ ? 1.0f : 0.0f};
                }
                break;
            case DrawClass::ShadowVolume:
            case DrawClass::Count:
                break;
        }
        return {.role = MotionRole::Keeps};
    }

    const Image &Drawing() const { return drawing_to_ != TextureId::None ? Current(drawing_to_) : drawing_interface_ ? interface_ : Screen(); }

    // The screen being drawn on: the scene's target, or after the split, the window's.
    const Image &Screen() const { return split_ ? window_ : target_; }

    bool IsScreen(const Image &image) const { return image.image == target_.image || (window_.image != VK_NULL_HANDLE && image.image == window_.image); }

    // Interface draws go into its own target, which starts each frame clear, until something else touches the screen.
    void DrawIntoInterface() {
        interface_holds_ = true;
        UseInterface();
    }

    // The interface's depth starts each frame as the scene's, copied the first time something needs it, so a menu's draw sees the depth it saw when the two
    // were one; the scene's then keeps the world, whatever the menu clears or draws.
    void EnsureInterfaceDepth() {
        if (interface_depth_ready_) {
            return;
        }
        if (scaled_) {
            // The interface's depth is the window's size: the scene's carried to it.
            CarryDepth(interface_depth_image_, interface_depth_view_, interface_.width, interface_.height);
            interface_depth_ready_ = true;
            return;
        }
        PauseRendering();
        Frame                  &frame = frames_[frame_index_];
        constexpr VkImageLayout kAttachment = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        if (!scene_depth_touched_) {
            // The scene's depth is still the frame's clear, so the same clear gives what a copy would, without copying the screen's depth and stencil (milliseconds at 4K).
            Barrier(frame.commands, interface_depth_image_, kAttachment, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                    VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, 1, kDepthAspects);
            const VkClearDepthStencilValue far = kFrameDepthClear;
            const VkImageSubresourceRange  range = {kDepthAspects, 0, 1, 0, 1};
            vkCmdClearDepthStencilImage(frame.commands, interface_depth_image_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &far, 1, &range);
            Barrier(frame.commands, interface_depth_image_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, kAttachment, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, 1, kDepthAspects);
            interface_depth_ready_ = true;
            return;
        }
        Barrier(frame.commands, depth_image_, kAttachment, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                VK_ACCESS_2_TRANSFER_READ_BIT, 1, kDepthAspects);
        Barrier(frame.commands, interface_depth_image_, kAttachment, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, 1, kDepthAspects);
        std::array<VkImageCopy, 2> copies = {};
        copies[0].srcSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
        copies[0].dstSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
        copies[0].extent = {target_width_, target_height_, 1};
        copies[1] = copies[0];
        copies[1].srcSubresource.aspectMask = VK_IMAGE_ASPECT_STENCIL_BIT;
        copies[1].dstSubresource.aspectMask = VK_IMAGE_ASPECT_STENCIL_BIT;
        vkCmdCopyImage(frame.commands, depth_image_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, interface_depth_image_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<std::uint32_t>(copies.size()),
                       copies.data());
        Barrier(frame.commands, depth_image_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, kAttachment, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, 1, kDepthAspects);
        Barrier(frame.commands, interface_depth_image_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, kAttachment, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, 1, kDepthAspects);
        interface_depth_ready_ = true;
    }

    // Which depth the screen is drawn against: the scene's, or for a draw of the interface's pass that stays on the screen, the interface's.
    void ScreenDepth(bool interface_depth) {
        if (interface_depth) {
            EnsureInterfaceDepth();
        } else {
            EnsureWindowDepth();
        }
        if (screen_on_interface_depth_ != interface_depth) {
            PauseRendering();
            screen_on_interface_depth_ = interface_depth;
        }
    }

    // Draws into the interface's target from here, without saying it holds anything: a clear of its depth alone doesn't.
    void UseInterface() {
        if (drawing_interface_) {
            return;
        }
        if (first_pass_) {
            EnsureRendering(); // the screen's clear at the start of a frame comes first
        }
        PauseRendering();
        drawing_interface_ = true;
    }

    // Lays what the interface's target holds over the screen, and empties it, so that what comes next covers or reads it as it did when drawn straight on.
    // Onto the screen even while a surface is being drawn to, which carries on after.
    // Whether the screen holds linear light now: before the frame's finish, and outside the game's own effects (EnterEncoding).
    bool ScreenLinear() const { return scene_linear_ && !scene_encoded_; }

    // Whether what's drawn now goes onto linear light: the screen or a surface while the screen holds it. The interface's target is always in the display's encoding.
    bool DrawingLinear() const { return ScreenLinear() && !(drawing_interface_ && drawing_to_ == TextureId::None); }

    // What the game blends (its effects: glows, flames, energy and dust; its see-through surfaces; its depth of field and haze) is stacks of layers made
    // to add up in the display's encoding, and loses its look in linear light, which no weight per layer gives back. So while it draws, the screen holds
    // that encoding: converted exactly (Convert, only encoding) when it begins. Light falls on what's solid. A bridge, the owner's choice of 2026-11-11,
    // until each is replaced by its own modern kind: particles, emissive surfaces with bloom, real lights, and new depth of field and haze.
    // The shadow volumes' darkening and 2D laid over the world ignoring depth are the game's too, and go with its blends, so their look never depends on
    // what came before them. A draw writing no colour changes nothing.
    // What's solid (opaque, cutout, a decal that doesn't blend) replaces what's under it, blending nothing, so it draws onto whichever the screen holds:
    // its light written as it is, or encoded, which the next conversion gives back exactly. The screen goes back to linear light only for what blends
    // in it (the depth of field's blur, the frame's finish): each conversion is a pass over the whole screen, and a town switching for every solid draw
    // after an effect spent several milliseconds a frame at 4K on them. A cutout whose edges blend (soft edges: fences, leaves, a speech bubble's
    // outline) is the game's blending at its edges, and goes with its blends, so its edges look as drawn whatever came before.
    // A path's ground (MeshDraw::path_map) is ground, blended only at its soft edge: it stays in linear light, as the ground round it.
    void FollowKind(const Classed &classed, const Material &material, bool path = false) {
        if (!material.writes_color) {
            return;
        }
        const bool layered = classed.draw_class == DrawClass::Decal && material.blend != Blend::Opaque && !path; // the sky's, water's and the opening's layers
        const bool soft_edges = classed.rule == ClassRule::SoftEdges;
        if (classed.draw_class == DrawClass::Effect || classed.draw_class == DrawClass::Transparent || classed.draw_class == DrawClass::ShadowVolume ||
            classed.draw_class == DrawClass::Screen || layered || soft_edges) {
            EnterEncoding();
        }
    }

    void EnterEncoding() {
        if (!ScreenLinear()) {
            return;
        }
        PauseRendering();
        Convert(target_, false);
        scene_encoded_ = true;
    }

    void LeaveEncoding() {
        if (!scene_linear_ || !scene_encoded_) {
            return;
        }
        PauseRendering();
        Convert(target_, true);
        scene_encoded_ = false;
        if (!fires_waiting_.empty() && playing_tick_ != nullptr) {
            // On the screen, whatever surface was being drawn to, which carries on after.
            const std::vector<Tick::DrawFires> waiting = std::exchange(fires_waiting_, {});
            const TextureId                    drawing_to = std::exchange(drawing_to_, TextureId::None);
            DrawFlames(*playing_tick_, waiting);
            drawing_to_ = drawing_to;
        }
    }

    // Before a draw on the screen that covers what's under it (all but light added to it: a fade, a see-through surface, a darkening), or that writes
    // depth in front of them, the flames waiting go under it, as they did drawn at once. Light added to light needn't wait, so the game's glowing
    // effects among the flames still don't convert the screen for each.
    void CoverFlames(const Material &material) {
        if (!fires_waiting_.empty() && ((material.writes_color && material.blend != Blend::Additive && material.blend != Blend::AddFixed) || material.depth_write)) {
            FlushFlames();
        }
    }

    // The flames waiting for the screen to hold light, drawn now: before anything reads the screen (a copy of it, a fire's heat, water's
    // refraction), which then sees them as it did when each was drawn at once.
    void FlushFlames() {
        if (!fires_waiting_.empty()) {
            LeaveEncoding();
        }
    }

    // Before colour is drawn on part of a surface holding the other kind, the surface is converted to the draw's, exactly, so it holds one kind
    // throughout: a finished picture back to linear, or linear light into the encoding once the screen has gone to it for the game's blends. Before
    // rendering begins, as converting needs it paused.
    void BeforeWrite(bool whole) {
        if (drawing_to_ == TextureId::None || whole) {
            return;
        }
        const bool linear = DrawingLinear();
        if (linear != linear_held_.contains(drawing_to_)) {
            PauseRendering();
            Convert(Current(drawing_to_), linear);
            NoteHeld(drawing_to_, linear);
        }
    }

    // A surface drawn on holds what it was drawn in.
    void NoteWritten() {
        if (drawing_to_ != TextureId::None) {
            NoteHeld(drawing_to_, DrawingLinear());
        }
    }

    bool WholeOf(const Tick::Blit &step) const {
        const Image &to = Current(step.to);
        return step.to_rect.x == 0 && step.to_rect.y == 0 && step.to_rect.width >= to.logical_width && step.to_rect.height >= to.logical_height;
    }

    void NoteHeld(TextureId id, bool linear) {
        if (linear) {
            linear_held_.insert(id);
        } else {
            linear_held_.erase(id);
        }
    }

    static Color Decode(const Color &color) {
        const auto channel = [](float c) { return c <= 0.04045f ? std::max(c, 0.0f) / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); };
        return {channel(color.r), channel(color.g), channel(color.b), color.a};
    }

    // 2D on the screen past the world brings the frame's finish: what's laid over the whole picture (the interface's passes, fades, the title's, opening's and
    // attract's pictures), which the game made for the display's encoding. Depth of field and the shadow volumes' darkening are full-frame too, but are
    // the scene's own steps. The darkening is known by its class as well as its pass: the attract movie's frame is one pass with the darkening among
    // it, and ended there the light would leave the fires after it undrawn.
    bool EndsLinear(const Tick::FlatRecord &record) const {
        switch (playing_pass_.value_or(Pass::Screen)) {
            case Pass::Overlay:
            case Pass::Menu:
            case Pass::Fade:
            case Pass::Title:
            case Pass::Screen:
                return true;
            case Pass::DepthOfField:
            case Pass::Shadows:
                return false;
            default:
                return (record.layer == Layer2D::Cover || record.layer == Layer2D::Window) && record.classed.draw_class != DrawClass::ShadowVolume;
        }
    }

    // The frame's finish: the screen's linear light tone-mapped for SDR and encoded, in place, once, and any surface's with it. From here the frame is
    // drawn in the display's encoding, as the game's art is: the interface, the 2D over the frame, anti-aliasing and the output pass work as they did before
    // the scene was linear, and nothing holds linear light until the next frame starts. Where interface draws come before some of the world (menu models,
    // a few effects), that world is drawn in the display's encoding too.
    void FinishScene() {
        if (!scene_linear_) {
            return;
        }
        if (!fires_waiting_.empty()) {
            LeaveEncoding(); // the flames waiting for light
        }
        PauseRendering();
        // In one pass over the screen: back to light if the game's blends left it in the encoding, bloom added, tone-mapped and encoded. Separate,
        // the three passes cost a millisecond and more a frame at 4K.
        const bool from_encoded = scene_encoded_;
        scene_encoded_ = false;
        scene_linear_ = false;
        const float bloom = Bloom(from_encoded);
        Convert(target_, false, !frame_hdr_, from_encoded, bloom);
        for (const TextureId id : linear_held_) {
            Convert(Current(id), false, false);
        }
        linear_held_.clear();
    }

    // Bloom: light past white spread around what gives it, as through a lens, at the finish, before the tone map, from the scene alone (the interface goes
    // on after). A pyramid of levels each half the size of the one before, down to about a sixty-fourth of the frame's height, so that it spreads over the
    // same share of the picture at any size: the first takes from the screen only what's past the threshold, and each is added, spread, to the one above
    // it; the largest is left for the finish to add, at the strength this returns: the host's shared between the levels (0 for none). From a screen
    // holding the encoding (from_encoded), the first level decodes as it reads.
    float Bloom(bool from_encoded) {
        if (!(bloom_now_ > 0.0f) || !std::isfinite(bloom_now_)) {
            return 0.0f;
        }
        const VkCommandBuffer commands = frames_[frame_index_].commands;
        // The screen's own letterbox, whatever's being drawn to now: the interface may finish the frame while a surface is.
        const PixelRect       frame = fit_ == FrameFit::Letterbox ? FramePixels() : PixelRect{0, 0, static_cast<std::int32_t>(target_width_), static_cast<std::int32_t>(target_height_)};
        const float           smallest = static_cast<float>(std::max(frame.bottom - frame.top, 1)) / 64.0f;
        std::uint32_t         width = target_width_;
        std::uint32_t         height = target_height_;
        int                   levels = 0;
        while (levels < static_cast<int>(bloom_.size())) {
            width = std::max(1u, (width + 1) / 2);
            height = std::max(1u, (height + 1) / 2);
            if (levels > 0 && static_cast<float>(height) < smallest) {
                break;
            }
            MakeWorkImage(commands, bloom_[levels], width, height, 0);
            levels++;
        }
        Material smooth;
        smooth.filter = Filter::Linear;
        smooth.wrap_u = smooth.wrap_v = Wrap::Clamp;
        const VkSampler linear = pipelines_.SamplerFor(smooth);
        const auto      read = [&](const Image &image) { return std::array<VkDescriptorImageInfo, 1>{{{linear, image.view, VK_IMAGE_LAYOUT_GENERAL}}}; };
        BloomConstants  constants = {.threshold = kBloomThreshold, .knee = kBloomKnee, .strength = 1.0f, .first = from_encoded ? 2.0f : 1.0f};
        FramePass(commands, bloom_[0], pipelines_.BloomDown(), read(target_), constants, false);
        if (glows_drawn_) {
            // The frame's glows (DrawGlows) added to the first level, before the levels below are made from it, so the pyramid spreads them as it
            // spreads light past white.
            FramePass(commands, bloom_[0], pipelines_.BloomUp(), read(glow_image_), constants, true);
        }
        glows_drawn_ = false;
        constants.first = 0.0f;
        for (int level = 1; level < levels; level++) {
            FramePass(commands, bloom_[level], pipelines_.BloomDown(), read(bloom_[level - 1]), constants, false);
        }
        for (int level = levels - 1; level > 0; level--) {
            FramePass(commands, bloom_[level - 1], pipelines_.BloomUp(), read(bloom_[level]), constants, true);
        }
        return bloom_now_ / static_cast<float>(levels);
    }

    // Finishes an image holding linear light in place, tone-mapped or only encoded, or (undo) brings one only encoded back to linear. Surfaces are only
    // encoded, so that undoing is exact: a surface's highlights drawn back after the finish clip where the screen's eased.
    void Convert(const Image &image, bool undo, bool tone_map = false, bool from_encoded = false, float bloom = 0.0f) {
        const VkCommandBuffer commands = frames_[frame_index_].commands;
        CopiesDone(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_.Finish());
        const VkDescriptorImageInfo scene = {VK_NULL_HANDLE, image.view, VK_IMAGE_LAYOUT_GENERAL};
        // Bloom's largest level when it's added; otherwise the white texture stands in, never read.
        Material smooth;
        smooth.filter = Filter::Linear;
        smooth.wrap_u = smooth.wrap_v = Wrap::Clamp;
        const bool                  glows = bloom > 0.0f; // only Bloom gives one, having just made its pyramid
        const Image                &stand_in = Current(white_);
        const VkDescriptorImageInfo glow = glows ? VkDescriptorImageInfo{pipelines_.SamplerFor(smooth), bloom_[0].view, VK_IMAGE_LAYOUT_GENERAL}
                                                 : VkDescriptorImageInfo{pipelines_.SamplerFor(smooth), stand_in.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        std::array<VkWriteDescriptorSet, 2> writes = {};
        writes[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[0].descriptorCount = 1;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[0].pImageInfo = &scene;
        writes[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[1].dstBinding = 1;
        writes[1].descriptorCount = 1;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[1].pImageInfo = &glow;
        pipelines_.PushDescriptors()(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_.FinishLayout(), 0, static_cast<std::uint32_t>(writes.size()), writes.data());
        PixelRect frame = {0, 0, static_cast<std::int32_t>(image.width), static_cast<std::int32_t>(image.height)};
        if (glows && &image == &target_ && fit_ == FrameFit::Letterbox) {
            frame = Both(frame, FramePixels());
        }
        const FinishConstants constants = {.size = {image.width, image.height},
                                           .tone_map = tone_map ? 1u : 0u,
                                           .toe = host_.tone_map_toe,
                                           .undo = undo ? 1u : 0u,
                                           .from_encoded = from_encoded ? 1u : 0u,
                                           .bloom = glows ? bloom : 0.0f,
                                           .frame = {static_cast<std::uint32_t>(std::max(frame.left, 0)), static_cast<std::uint32_t>(std::max(frame.top, 0)),
                                                     static_cast<std::uint32_t>(std::max(frame.right, 0)), static_cast<std::uint32_t>(std::max(frame.bottom, 0))}};
        vkCmdPushConstants(commands, pipelines_.FinishLayout(), VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), &constants);
        vkCmdDispatch(commands, (image.width + 7) / 8, (image.height + 7) / 8, 1);
        CopiesDone(commands);
    }

    // The fog and projection the world on the screen is drawn with, for the shadows' darkening (DarkenShadowsByFog): the last fogged mesh's.
    void NoteSceneFog(const Tick::MeshRecord &record) {
        if (record.interface_depth) {
            return;
        }
        if (!scene_projection_known_ || record.projection != scene_projection_) {
            Mat4 unproject{};
            if (!Invert(record.projection, &unproject)) {
                return;
            }
            scene_projection_ = record.projection;
            for (std::size_t c = 0; c < 4; c++) {
                scene_unproject_w_[c] = unproject[c * 4 + 3];
            }
            scene_projection_known_ = true;
        }
        if (record.draw.material.fogged) {
            // The shadows fade by this mesh's fog at this mesh's distances: kept together, whatever's drawn after.
            scene_fog_ = record.draw.lighting.fog;
            fog_unproject_w_ = scene_unproject_w_;
            scene_fog_known_ = true;
        }
    }

    // The game darkens the screen where the shadow volumes marked it by one amount, after the world's fog, so a shadow deep in the fog stays as dark as a
    // near one. Here it's darkened by that amount times how clear of fog the surface under it is (shadow_fog.frag), from the scene's depth, read-only
    // while the stencil is tested: shadows fade into the fog with what they fall on. Until shadow maps (step 8) make shadow part of the light, which the
    // fog then covers anyway. The fog is the last fogged mesh's on the screen, as every one of a scene's shares it, so far as the game sets it; a shadow
    // falling on something unfogged in a fogged scene fades with that fog too. Without a fogged world drawn yet, or depth the GPU can read, the game's
    // own darkening is drawn.
    bool DarkenShadowsByFog(const Tick &tick, const Tick::FlatRecord &record) {
        const std::span<const Vertex2D> vertices = tick.FlatVertices(record);
        if (record.material.shadow_volume != ShadowVolume::InShadow || record.material.blend != Blend::Darken || split_ || !scene_fog_known_ || depth_read_view_ == VK_NULL_HANDLE ||
            screen_on_interface_depth_ || vertices.empty() || pipelines_.ShadowFog() == VK_NULL_HANDLE) {
            return false;
        }
        PauseRendering();
        const VkCommandBuffer   commands = frames_[frame_index_].commands;
        constexpr VkImageLayout kAttachment = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        constexpr VkImageLayout kReading = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        Barrier(commands, depth_image_, kAttachment, kReading, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT, 1, kDepthAspects);
        VkRenderingAttachmentInfo color = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        color.imageView = target_.view;
        color.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingAttachmentInfo depth = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        depth.imageView = depth_view_;
        depth.imageLayout = kReading;
        depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_NONE;
        VkRenderingInfo rendering = {VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea.extent = {target_width_, target_height_};
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &color;
        rendering.pDepthAttachment = &depth;
        rendering.pStencilAttachment = &depth;
        vkCmdBeginRendering(commands, &rendering);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.ShadowFog());
        const VkViewport viewport = {0.0f, 0.0f, static_cast<float>(target_width_), static_cast<float>(target_height_), 0.0f, 1.0f};
        PixelRect        area = {0, 0, static_cast<std::int32_t>(target_width_), static_cast<std::int32_t>(target_height_)};
        if (LetterboxedHere()) {
            area = Both(area, FramePixels());
        }
        const VkRect2D scissor = {{area.left, area.top}, {static_cast<std::uint32_t>(std::max(0, area.right - area.left)), static_cast<std::uint32_t>(std::max(0, area.bottom - area.top))}};
        vkCmdSetViewport(commands, 0, 1, &viewport);
        vkCmdSetScissor(commands, 0, 1, &scissor);
        Material point;
        point.filter = Filter::Nearest;
        point.wrap_u = point.wrap_v = Wrap::Clamp;
        const VkDescriptorImageInfo read = {pipelines_.SamplerFor(point), depth_read_view_, kReading};
        VkWriteDescriptorSet        write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo = &read;
        pipelines_.PushDescriptors()(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.FullFrameLayout(), 0, 1, &write);
        ShadowFogConstants constants = {};
        std::ranges::copy(fog_unproject_w_, constants.unproject_w);
        constants.fog[0] = scene_fog_.offset;
        constants.fog[1] = scene_fog_.scale;
        constants.fog[2] = scene_fog_.minimum;
        constants.fog[3] = scene_fog_.maximum;
        constants.pixel[0] = 1.0f / static_cast<float>(target_width_);
        constants.pixel[1] = 1.0f / static_cast<float>(target_height_);
        constants.darkness = std::clamp(vertices.front().color.a, 0.0f, 1.0f);
        vkCmdPushConstants(commands, pipelines_.FullFrameLayout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(constants), &constants);
        vkCmdDraw(commands, 3, 1, 0, 0);
        vkCmdEndRendering(commands);
        Barrier(commands, depth_image_, kReading, kAttachment, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, 1, kDepthAspects);
        CopiesDone(commands); // what's drawn next reads the screen just darkened
        return true;
    }

    void LayInterface() {
        if (drawing_interface_) {
            PauseRendering();
            drawing_interface_ = false;
        }
        if (!interface_holds_) {
            return;
        }
        // Holding only the world's own pictures of the screen (a fire's heat shimmer, drawn in the interface's layer), it's laid on the scene before the
        // split, at the scene's size, so the rest of the world stays there too. Anything of the interface's own brings the split.
        if (interface_holds_own_ || !scaled_) {
            Split();
        }
        FinishScene(); // the interface is in the display's encoding
        PauseRendering();
        const TextureId drawing_to = std::exchange(drawing_to_, TextureId::None);
        EnsureRendering();
        DrawInterfaceOver(frames_[frame_index_].commands, Screen().width, Screen().height, MotionHere());
        interface_holds_ = false;
        interface_holds_own_ = false;
        interface_clear_ = true;
        if (drawing_to != TextureId::None) {
            PauseRendering();
            drawing_to_ = drawing_to;
        }
    }

    // The interface's layer over what's being drawn on, of the size given (its viewport set): filtered where the two differ in size. The composite pipeline
    // is made for a depth attachment, which it leaves alone.
    void DrawInterfaceOver(VkCommandBuffer commands, std::uint32_t width, std::uint32_t height, bool motion) {
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.Composite(motion));
        const VkRect2D scissor = {{0, 0}, {width, height}};
        vkCmdSetScissor(commands, 0, 1, &scissor);
        Material laid;
        laid.filter = interface_.width == width && interface_.height == height ? Filter::Nearest : Filter::Linear;
        VkDescriptorImageInfo image = {pipelines_.SamplerFor(laid), interface_.view, VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet  write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo = &image;
        pipelines_.PushDescriptors()(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.Layout(), 0, 1, &write);
        vkCmdDraw(commands, 3, 1, 0, 0);
    }

    void PauseRendering() {
        if (rendering_) {
            vkCmdEndRendering(frames_[frame_index_].commands);
            rendering_ = false;
            CopiesDone(frames_[frame_index_].commands); // whatever comes next may read what was just drawn
        }
    }

    void EnsureRendering() {
        if (rendering_) {
            return;
        }
        Frame       &frame = frames_[frame_index_];
        const Image &target = Drawing();
        const bool   clear = first_pass_ && !drawing_interface_; // BeginTick starts on the screen
        const bool   clear_interface = drawing_interface_ && interface_clear_;
        VkRenderingAttachmentInfo color = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        color.imageView = target.view;
        color.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        color.loadOp = clear || clear_interface ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        const Color frame_clear = DrawingLinear() ? Decode(host_.clear_color) : host_.clear_color;
        color.clearValue.color = clear_interface ? VkClearColorValue{{0.0f, 0.0f, 0.0f, 0.0f}} : VkClearColorValue{{frame_clear.r, frame_clear.g, frame_clear.b, frame_clear.a}};
        interface_clear_ = interface_clear_ && !clear_interface;
        const bool own_depth = target.depth_view != VK_NULL_HANDLE;
        VkRenderingAttachmentInfo depth = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        const bool interface_depth = drawing_to_ == TextureId::None && (drawing_interface_ || screen_on_interface_depth_);
        depth.imageView = interface_depth                              ? interface_depth_view_
                          : own_depth                                  ? target.depth_view
                          : split_ && drawing_to_ == TextureId::None ? window_depth_view_
                                                                       : depth_view_;
        rendering_scene_depth_ = depth.imageView == depth_view_;
        const bool reading_depth = refracting_ || projecting_;
        depth.imageLayout = reading_depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth.loadOp = clear && !interface_depth && !reading_depth ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        depth.storeOp = reading_depth ? VK_ATTACHMENT_STORE_OP_NONE : VK_ATTACHMENT_STORE_OP_STORE;
        depth.clearValue.depthStencil = kFrameDepthClear;
        // The screen's motion and reactive beside it: still and history counting, until something says otherwise.
        std::array<VkRenderingAttachmentInfo, 3> colors = {color, {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}, {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}};
        const bool                               motion = MotionHere() && !reading_depth; // water drawn from what's behind it writes none, nor a path laid on the ground
        if (motion) {
            for (std::size_t i = 1; i < 3; i++) {
                colors[i].imageView = i == 1 ? motion_image_.view : reactive_image_.view;
                colors[i].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
                colors[i].loadOp = clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
                colors[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
                colors[i].clearValue.color = VkClearColorValue{{0.0f, 0.0f, 0.0f, 0.0f}};
            }
        }
        VkRenderingInfo rendering = {VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea.extent = {target.width, target.height};
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = motion ? 3u : 1u;
        rendering.pColorAttachments = colors.data();
        // A surface that hasn't needed its own depth yet has none: what's drawn on it neither tests nor writes depth.
        const bool no_depth = drawing_to_ != TextureId::None && target.depth_deferred;
        rendering_scene_depth_ = rendering_scene_depth_ && !no_depth;
        rendering_depth_ = !no_depth;
        rendering.pDepthAttachment = no_depth ? nullptr : &depth;
        rendering.pStencilAttachment = no_depth ? nullptr : &depth;
        vkCmdBeginRendering(frame.commands, &rendering);
        VkViewport viewport = {0.0f, 0.0f, static_cast<float>(target.width), static_cast<float>(target.height), 0.0f, 1.0f};
        vkCmdSetViewport(frame.commands, 0, 1, &viewport);
        rendering_ = true;
        first_pass_ = first_pass_ && drawing_interface_;
    }

    // What's retired waits for the GPU to finish the frame that may use it: between frames, that's the one just submitted.
    Frame &Retiring() { return frames_[playing_ || frame_open_ ? frame_index_ : (frame_index_ + kFramesInFlight - 1) % kFramesInFlight]; }

    // The playing's object constants and point lights: a lean playing's apart (Frame::lean_objects).
    const Buffer &Objects() const {
        const Frame &frame = frames_[frame_index_];
        return lean_ && frame.lean_objects.buffer != VK_NULL_HANDLE ? frame.lean_objects : frame.objects;
    }
    const Buffer &PointLights() const {
        const Frame &frame = frames_[frame_index_];
        return lean_ && frame.lean_point_lights.buffer != VK_NULL_HANDLE ? frame.lean_point_lights : frame.point_lights;
    }

    // A frame a lean playing left open, sent as it is: before anything that needs the GPU to have it, or another frame to begin.
    void CloseOpenFrame() {
        if (!frame_open_) {
            return;
        }
        frame_open_ = false;
        showing_ = false;
        Frame &frame = frames_[frame_index_];
        Stamp(kFinishing); // the frame's end
        SendFrame(frame);
    }

    // Commands that keep their place among what's being played; outside a frame they run at once.
    void Recording(const std::function<void(VkCommandBuffer)> &record) {
        if (!playing_) {
            // What a frame left open recorded comes first. Paced, where frames are left open, the game's thread only describes, so only the render
            // thread gets here then, between frames.
            CloseOpenFrame();
            // The frame just submitted may still be reading or writing the same things.
            std::vector<Buffer> filled;
            gpu_.OneShot([&](VkCommandBuffer commands) {
                CopiesDone(commands);
                FlushFills(commands, filled);
                record(commands);
                CopiesDone(commands);
            });
            for (Buffer &staging : filled) {
                gpu_.DestroyBuffer(staging);
            }
            return;
        }
        PauseRendering();
        FlushFills(frames_[frame_index_].commands, frames_[frame_index_].retired_buffers);
        record(frames_[frame_index_].commands);
    }

    // A buffer in the GPU's own memory (Gpu::Placement::Device) filled by a copy from staging, queued: done before anything that could use it,
    // as the next frame begins or the next recording outside one (FlushFills). The caller holds gpu_lock_.
    void Fill(VkBuffer target, const void *data, VkDeviceSize bytes) {
        if (bytes == 0) {
            return;
        }
        Buffer staging = gpu_.MakeBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        std::memcpy(staging.mapped, data, bytes);
        fills_.push_back({staging, target, bytes});
    }

    void FillVertices(VkBuffer target, std::span<const Vertex3D> vertices) {
        std::vector<GpuVertex3D> out(vertices.size());
        WriteVertices(out.data(), vertices);
        Fill(target, out.data(), out.size() * sizeof(GpuVertex3D));
    }

    // The fills queued, copied; their staging handed to `retire`, to go once the copies are done.
    void FlushFills(VkCommandBuffer commands, std::vector<Buffer> &retire) {
        if (fills_.empty()) {
            return;
        }
        for (const PendingFill &fill : fills_) {
            const VkBufferCopy copy = {0, 0, fill.bytes};
            vkCmdCopyBuffer(commands, fill.staging.buffer, fill.target, 1, &copy);
            retire.push_back(fill.staging);
        }
        fills_.clear();
        CopiesDone(commands);
    }

    void Copy(const Image &from, const TexelRect &from_rect, const Image &to, const TexelRect &to_rect, VkFilter filter) {
        const CopyPixels pixels = PlaceCopy(from, from_rect, to, to_rect);
        const std::int32_t width = pixels.from.right - pixels.from.left;
        const std::int32_t height = pixels.from.bottom - pixels.from.top;
        if (width <= 0 || height <= 0 || pixels.to.right <= pixels.to.left || pixels.to.bottom <= pixels.to.top) {
            return;
        }
        Recording([&](VkCommandBuffer commands) {
            if (from.image != to.image) {
                RecordBlit(commands, from, pixels.from, to, pixels.to, filter);
                return;
            }
            // The rectangles may overlap, which a copy within one image can't do: texture animations slide frames along a sheet.
            const Image    &scratch = Scratch(commands, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height));
            const PixelRect middle = {0, 0, width, height};
            RecordBlit(commands, from, pixels.from, scratch, middle, VK_FILTER_NEAREST);
            RecordBlit(commands, scratch, middle, to, pixels.to, filter);
        });
    }

    // Kept between copies, since texture animations make them every tick. Grows to the largest asked for.
    const Image &Scratch(VkCommandBuffer commands, std::uint32_t width, std::uint32_t height) {
        if (scratch_.width >= width && scratch_.height >= height) {
            return scratch_;
        }
        Image larger = gpu_.MakeImage(std::max(width, scratch_.width), std::max(height, scratch_.height), 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, kSceneFormat);
        if (scratch_.image != VK_NULL_HANDLE) {
            Retiring().retired.push_back(scratch_);
        }
        scratch_ = larger;
        scratch_.surface = true;
        Barrier(commands, scratch_.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
        return scratch_;
    }

    // Every level of a texture after its first made again from the one before it (mips.comp): each texel the four it covers, weighted by their
    // alpha, so a cutout's clear texels don't darken its leaves at a distance. The chain a texture that came with one level is given
    // (Image::auto_mips). Outside drawing.
    void MakeMips(VkCommandBuffer commands, const Image &image) {
        if (image.level_views.size() != image.levels) {
            return;
        }
        Barrier(commands, image.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, image.levels);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_.Mips());
        for (std::uint32_t level = 1; level < image.levels; level++) {
            const std::array<VkDescriptorImageInfo, 2> views = {{{VK_NULL_HANDLE, image.level_views[level - 1], VK_IMAGE_LAYOUT_GENERAL},
                                                                 {VK_NULL_HANDLE, image.level_views[level], VK_IMAGE_LAYOUT_GENERAL}}};
            std::array<VkWriteDescriptorSet, 2> writes = {};
            for (std::uint32_t i = 0; i < writes.size(); i++) {
                writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                writes[i].dstBinding = i;
                writes[i].descriptorCount = 1;
                writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
                writes[i].pImageInfo = &views[i];
            }
            pipelines_.PushDescriptors()(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_.MipsLayout(), 0, static_cast<std::uint32_t>(writes.size()), writes.data());
            const std::uint32_t width = std::max(image.width >> level, 1u);
            const std::uint32_t height = std::max(image.height >> level, 1u);
            vkCmdDispatch(commands, (width + 7) / 8, (height + 7) / 8, 1);
            // The next level reads this one.
            Barrier(commands, image.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                    VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT, image.levels);
        }
        Barrier(commands, image.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT, image.levels);
    }

    // The chains of the textures changed since they were made, made again before a mesh draws: once a texture however many copies its
    // animation made, and drawing paused only where one is stale.
    void RemakeStaleMips() {
        if (mips_stale_.empty() || moment_ != nullptr) {
            return;
        }
        PauseRendering();
        Recording([&](VkCommandBuffer commands) {
            for (const auto &[_, image] : mips_stale_) {
                MakeMips(commands, image);
            }
        });
        mips_stale_.clear();
    }

    void RecordBlit(VkCommandBuffer commands, const Image &from, const PixelRect &from_pixels, const Image &to, const PixelRect &to_pixels, VkFilter filter) {
        const bool plain_from = !from.surface && !IsScreen(from);
        const bool plain_to = !to.surface && !IsScreen(to);
        if (plain_from) {
            Barrier(commands, from.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                    VK_ACCESS_2_MEMORY_READ_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT, from.levels);
        }
        if (plain_to) {
            Barrier(commands, to.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                    VK_ACCESS_2_MEMORY_READ_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, to.levels);
        }
        VkImageBlit blit = {};
        blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        blit.srcOffsets[0] = {from_pixels.left, from_pixels.top, 0};
        blit.srcOffsets[1] = {from_pixels.right, from_pixels.bottom, 1};
        blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        blit.dstOffsets[0] = {to_pixels.left, to_pixels.top, 0};
        blit.dstOffsets[1] = {to_pixels.right, to_pixels.bottom, 1};
        vkCmdBlitImage(commands, from.image, VK_IMAGE_LAYOUT_GENERAL, to.image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit, filter);
        CopiesDone(commands);
        if (to.auto_mips) {
            mips_stale_[to.image] = to;
        }
        if (plain_from) {
            Barrier(commands, from.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0,
                    VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT, from.levels);
        }
        if (plain_to) {
            Barrier(commands, to.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                    VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT, to.levels);
        }
    }

    // Makes what's been copied visible to everything after it.
    static void CopiesDone(VkCommandBuffer commands, VkPipelineStageFlags2 next_stage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                           VkAccessFlags2 next_access = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT) {
        VkMemoryBarrier2 memory = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
        memory.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        memory.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        memory.dstStageMask = next_stage;
        memory.dstAccessMask = next_access;
        VkDependencyInfo dependency = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dependency.memoryBarrierCount = 1;
        dependency.pMemoryBarriers = &memory;
        vkCmdPipelineBarrier2(commands, &dependency);
    }

    static void BarrierDepth(VkCommandBuffer commands, VkImage image) {
        Barrier(commands, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT,
                VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, 1, kDepthAspects);
    }

    static void WriteVertices(GpuVertex3D *out, std::span<const Vertex3D> vertices) {
        for (const Vertex3D &vertex : vertices) {
            *out++ = {vertex.position.x, vertex.position.y, vertex.position.z, vertex.normal.x, vertex.normal.y, vertex.normal.z,
                      vertex.u,          vertex.v,          vertex.color.r,    vertex.color.g,  vertex.color.b,  vertex.color.a, vertex.occlusion};
        }
    }

    void CreateDrawing() {
        for (Frame &frame : frames_) {
            frame.vertices = gpu_.MakeBuffer(kVertexBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, Gpu::Placement::Shared);
            frame.objects = gpu_.MakeBuffer(kObjectBytes, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, Gpu::Placement::Shared);
            frame.point_lights = gpu_.MakeBuffer(kPointLightBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, Gpu::Placement::Shared);
            if (host_.paced && host_.lean_ticks) {
                frame.lean_objects = gpu_.MakeBuffer(kObjectBytes, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, Gpu::Placement::Shared);
                frame.lean_point_lights = gpu_.MakeBuffer(kPointLightBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, Gpu::Placement::Shared);
            }
            frame.uploads = gpu_.MakeBuffer(kUploadBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                                                              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, Gpu::Placement::Shared);
        }
        shadow_stand_in_ = MakeClearedShadowMap(1);
        environment_ = gpu_.MakeEnvironmentMap(kEnvironmentSize); // made from the start, so water can always bind it; filled at a frame's first water
        last_frame_ = static_cast<TextureId>(Surface({.width = target_width_, .height = target_height_, .shares_scene_depth = true}));
        older_frame_ = MakeSurface(textures_.at(last_frame_), true, false);
        // Draws without a texture still bind one.
        white_ = CreateTexture({.name = "white", .width = 1, .height = 1});
        const std::array<std::uint8_t, 4> white = {255, 255, 255, 255};
        UpdateTexture(white_, 0, {0, 0, 1, 1}, white);
        // And lit ones without a normal map, a flat one.
        flat_ = CreateTexture({.name = "flat normal", .width = 1, .height = 1});
        const std::array<std::uint8_t, 4> flat = {128, 128, 255, 255};
        UpdateTexture(flat_, 0, {0, 0, 1, 1}, flat);
        if (pipelines_.Motion()) {
            MakeSmaaTables();
        }
    }

    void DestroyDrawing() {
        for (auto &[id, image] : textures_) {
            gpu_.DestroyImage(image);
        }
        for (auto &[id, twin] : twins_) {
            gpu_.DestroyImage(twin.image);
        }
        for (PendingFill &fill : fills_) {
            gpu_.DestroyBuffer(fill.staging);
        }
        fills_.clear();
        for (auto &[id, mesh] : meshes_) {
            gpu_.DestroyBuffer(mesh.vertices);
            gpu_.DestroyBuffer(mesh.indices);
            for (Buffer *kept : {&mesh.previous, &mesh.rest, &mesh.influences, &mesh.targets}) {
                if (kept->buffer != VK_NULL_HANDLE) {
                    gpu_.DestroyBuffer(*kept);
                }
            }
        }
        gpu_.DestroyImage(older_frame_);
        gpu_.DestroyImage(target_);
        gpu_.DestroyImage(interface_);
        gpu_.DestroyImage(shown_);
        if (window_.image != VK_NULL_HANDLE) {
            gpu_.DestroyImage(window_);
            window_ = {};
        }
        DestroyMotion();
        if (scratch_.image != VK_NULL_HANDLE) {
            gpu_.DestroyImage(scratch_);
        }
        DestroyDepth();
    }

    static bool StripRectangle(std::span<const Vertex2D> strip, Layer2D layer, std::array<Vertex2D, 4> *quad) {
        if (strip.size() != 4 || (layer != Layer2D::Window && layer != Layer2D::Cover)) {
            return false;
        }
        *quad = {strip[0], strip[1], strip[3], strip[2]};
        return IsRectangle(*quad);
    }

    GpuVertex ToGpu(const Vertex2D &vertex, const Image &source, bool textured, const Placement &place, const AnchorShift &shift) const {
        const Image &target = Drawing();
        const float  x = vertex.x * place.scale_x + place.offset_x + shift.x;
        const float  y = vertex.y * place.scale_y + place.offset_y + shift.y;
        const float  u = textured ? (vertex.u * source.scale_x + source.offset_x) / static_cast<float>(source.width) : 0.0f;
        const float  v = textured ? (vertex.v * source.scale_y + source.offset_y) / static_cast<float>(source.height) : 0.0f;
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

    // With the frame letterboxed, nothing drawn on the screen shows past it.
    bool      LetterboxedHere() const { return drawing_to_ == TextureId::None && fit_ == FrameFit::Letterbox; }
    PixelRect FramePixels() const { return PlaceClip(Screen(), {0.0f, 0.0f, frame_.width, frame_.height}); }

    static PixelRect Both(const PixelRect &a, const PixelRect &b) { return {std::max(a.left, b.left), std::max(a.top, b.top), std::min(a.right, b.right), std::min(a.bottom, b.bottom)}; }

    // With class_view, each class has a colour. Soft-edged cutouts and transparency are split by why, since those are the ones to judge by eye.
    static std::array<float, 4> ClassColor(const Classed &classed) {
        switch (classed.draw_class) {
            case DrawClass::Opaque:
                return {0.25f, 0.55f, 1.0f, 1.0f};
            case DrawClass::Cutout:
                return classed.rule == ClassRule::SoftEdges ? std::array{1.0f, 0.55f, 0.0f, 1.0f} : std::array{0.0f, 1.0f, 1.0f, 1.0f};
            case DrawClass::Decal:
                return {1.0f, 0.0f, 0.0f, 1.0f};
            case DrawClass::Transparent:
                switch (classed.rule) {
                    case ClassRule::PartAlphaTexture:
                        return {1.0f, 0.6f, 0.8f, 1.0f};
                    case ClassRule::PartAlphaVertices:
                        return {0.65f, 0.4f, 1.0f, 1.0f};
                    default:
                        return {0.55f, 0.35f, 0.15f, 1.0f};
                }
            case DrawClass::Effect:
                return {1.0f, 0.0f, 1.0f, 1.0f};
            case DrawClass::ShadowVolume:
                return {0.35f, 0.0f, 0.55f, 1.0f};
            case DrawClass::Screen:
                return {1.0f, 1.0f, 0.0f, 1.0f};
            case DrawClass::Interface:
                return {0.4f, 1.0f, 0.3f, 1.0f};
            case DrawClass::Count:
                break;
        }
        return {0.0f, 0.0f, 0.0f, 0.0f};
    }

    void BindSurface(Frame &frame, const Material &material, bool textured, const Image &image, const Classed &classed, VkDescriptorBufferInfo *object = nullptr, const PixelRect *limit = nullptr,
                     const Placement *place = nullptr, bool over_the_window = false, const MotionUse &motion = {}) {
        const Image &drawing = Drawing();
        PixelRect    area = {0, 0, static_cast<std::int32_t>(drawing.width), static_cast<std::int32_t>(drawing.height)};
        if (material.clip) {
            area = PlaceClip(place != nullptr ? *place : drawing, *material.clip);
        }
        if (limit != nullptr) {
            area = Both(area, *limit);
        }
        if (LetterboxedHere() && !over_the_window) {
            area = Both(area, FramePixels());
        }
        const VkRect2D scissor = {{area.left, area.top}, {static_cast<std::uint32_t>(std::max(0, area.right - area.left)), static_cast<std::uint32_t>(std::max(0, area.bottom - area.top))}};
        vkCmdSetScissor(frame.commands, 0, 1, &scissor);
        const float blend_factor = std::min(material.blend_factor, 1.0f); // as an 8-bit target takes it
        const float factor[4] = {blend_factor, blend_factor, blend_factor, blend_factor};
        vkCmdSetBlendConstants(frame.commands, factor);

        // The world's textures, under TAA, a little sharper than the picture's own size picks: TAA settles the detail that adds over its frames.
        const float mip_bias = object != nullptr && (taa_ || fsr_on_) && drawing_to_ == TextureId::None && !drawing_interface_ && !split_ ? taa_mip_bias_ : 0.0f;
        VkDescriptorImageInfo descriptor = {pipelines_.SamplerFor(material, object != nullptr ? std::min(anisotropy_.load(), gpu_.MostAnisotropy()) : 0, mip_bias), image.view,
                                            image.surface || refracting_ ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        std::array<VkWriteDescriptorSet, 13> writes = {};
        writes[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[0].descriptorCount = 1;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[0].pImageInfo = &descriptor;
        writes[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[1].dstBinding = 1;
        writes[1].descriptorCount = 1;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[1].pBufferInfo = object;
        // A mesh's shaders read the point lights, whether or not any light it.
        const VkDescriptorBufferInfo lights = {PointLights().buffer, 0, kPointLightBytes};
        writes[2] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[2].dstBinding = 2;
        writes[2].descriptorCount = 1;
        writes[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[2].pBufferInfo = &lights;
        const VkDescriptorImageInfo shadows = {pipelines_.ShadowSampler(), SampledShadowMap().array, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        writes[3] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[3].dstBinding = 3;
        writes[3].descriptorCount = 1;
        writes[3].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[3].pImageInfo = &shadows;
        Material point;
        point.filter = Filter::Nearest;
        point.wrap_u = point.wrap_v = Wrap::Clamp;
        const VkDescriptorImageInfo depth = {pipelines_.SamplerFor(point), depth_read_view_, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        writes[4] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[4].dstBinding = 4;
        writes[4].descriptorCount = 1;
        writes[4].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[4].pImageInfo = &depth;
        // Water's planar reflection where this water has one, otherwise a stand-in it doesn't read.
        Material smooth;
        smooth.filter = Filter::Linear;
        smooth.wrap_u = smooth.wrap_v = Wrap::Clamp;
        const bool                  planar = refracting_ && water_planar_ && reflection_ != TextureId::None;
        const VkDescriptorImageInfo reflection = planar ? VkDescriptorImageInfo{pipelines_.SamplerFor(smooth), textures_.at(reflection_).view, VK_IMAGE_LAYOUT_GENERAL}
                                                        : VkDescriptorImageInfo{pipelines_.SamplerFor(smooth), Current(white_).view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        writes[5] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[5].dstBinding = 5;
        writes[5].descriptorCount = 1;
        writes[5].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[5].pImageInfo = &reflection;
        // And the generic environment, made at the frame's first water.
        const VkDescriptorImageInfo environment = {pipelines_.SamplerFor(smooth), environment_.cube, VK_IMAGE_LAYOUT_GENERAL};
        writes[6] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[6].dstBinding = 6;
        writes[6].descriptorCount = 1;
        writes[6].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[6].pImageInfo = &environment;
        const bool          with_environment = refracting_;
        std::uint32_t       written = object == nullptr ? 1u : with_environment ? 7u : refracting_ ? 6u : projecting_ ? 5u : 4u;
        // A mesh's ambient occlusion, where it's made for where the mesh is drawn; otherwise a stand-in it doesn't read.
        const bool                  occluded = object != nullptr && OcclusionHere();
        const VkDescriptorImageInfo occlusion = occluded ? VkDescriptorImageInfo{pipelines_.SamplerFor(smooth), occlusion_.view, VK_IMAGE_LAYOUT_GENERAL}
                                                         : VkDescriptorImageInfo{pipelines_.SamplerFor(smooth), Current(white_).view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        if (object != nullptr) {
            writes[written] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[written].dstBinding = 7;
            writes[written].descriptorCount = 1;
            writes[written].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[written].pImageInfo = &occlusion;
            written++;
        }
        // Water's own pattern where it has one (RecordMesh's), repeating as a river's texture does; otherwise a stand-in it doesn't read.
        Material repeating = smooth;
        repeating.wrap_u = repeating.wrap_v = Wrap::Repeat;
        const Image                &pattern_image = water_pattern_ != nullptr ? *water_pattern_ : Current(white_);
        const VkDescriptorImageInfo pattern = {pipelines_.SamplerFor(repeating), pattern_image.view,
                                               pattern_image.surface ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        if (refracting_) {
            writes[written] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[written].dstBinding = 8;
            writes[written].descriptorCount = 1;
            writes[written].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[written].pImageInfo = &pattern;
            written++;
        }
        // A lit mesh's normal map (RecordMesh's), repeating, filtered with its mips; otherwise a flat one it doesn't read.
        Material detailed = smooth;
        detailed.wrap_u = detailed.wrap_v = Wrap::Repeat;
        detailed.filter = Filter::Linear;
        const Image                &detail_image = detail_image_ != nullptr ? *detail_image_ : Current(flat_);
        const VkDescriptorImageInfo detail = {pipelines_.SamplerFor(detailed, std::min(anisotropy_.load(), gpu_.MostAnisotropy()), mip_bias), detail_image.view,
                                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        // And its occlusion map, else white: all the ambient.
        const Image                &occlusion_map = occlusion_image_ != nullptr ? *occlusion_image_ : Current(white_);
        const VkDescriptorImageInfo occluding = {pipelines_.SamplerFor(detailed, std::min(anisotropy_.load(), gpu_.MostAnisotropy()), mip_bias), occlusion_map.view,
                                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        if (object != nullptr) {
            writes[written] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[written].dstBinding = 9;
            writes[written].descriptorCount = 1;
            writes[written].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[written].pImageInfo = &detail;
            written++;
            writes[written] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[written].dstBinding = 10;
            writes[written].descriptorCount = 1;
            writes[written].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[written].pImageInfo = &occluding;
            written++;
        }
        // A path's map (RecordMesh's), clamped at the picture's edge; otherwise white, which isn't read.
        Material path_sampling = smooth;
        const Image                &path_map = path_image_ != nullptr ? *path_image_ : Current(white_);
        const VkDescriptorImageInfo path_ground = {pipelines_.SamplerFor(path_sampling), path_map.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        if (object != nullptr) {
            writes[written] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[written].dstBinding = 12;
            writes[written].descriptorCount = 1;
            writes[written].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[written].pImageInfo = &path_ground;
            written++;
        }
        const VkDescriptorBufferInfo records = {pulled_records_, 0, VK_WHOLE_SIZE};
        if (pulled_records_ != VK_NULL_HANDLE) {
            writes[written] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[written].dstBinding = 11;
            writes[written].descriptorCount = 1;
            writes[written].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[written].pBufferInfo = &records;
            written++;
        }
        pipelines_.PushDescriptors()(frame.commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.Layout(), 0, written, writes.data());

        SurfaceConstants constants = {};
        constants.fog_color[0] = material.fog_color.r;
        constants.fog_color[1] = material.fog_color.g;
        constants.fog_color[2] = material.fog_color.b;
        constants.missing_alpha = material.missing_alpha;
        constants.alpha_reference = material.alpha_reference;
        constants.alpha_test = static_cast<std::uint32_t>(material.alpha_test);
        constants.flags = (textured ? kTextured : 0u) | (material.black_is_clear ? kBlackIsClear : 0u) | (material.fogged ? kFog : 0u) |
                          (textured && (!image.has_alpha || material.ignore_texture_alpha) ? kNoTextureAlpha : 0u) |
                          (drawing_interface_ && drawing_to_ == TextureId::None && material.blend == Blend::Opaque ? kSolidAlpha : 0u) |
                          (DrawingLinear() ? kLinearOut : 0u) |
                          (textured && (linear_held_.contains(material.albedo) || (refracting_ && refraction_copy_linear_)) ? kTexelLinear : 0u) |
                          // The GS fogs a draw's colour, which Darken never uses (and Subtractive takes away more of, in a light fog), so the game's shade meshes
                          // and shadow cards stay as dark deep in the fog as near: fog fades how much they darken instead, with or without linear light.
                          (material.fogged && (material.blend == Blend::Darken || material.blend == Blend::Subtractive) ? kFogFadesAlpha : 0u);
        // A lit mesh on the linear scene's screen is lit in linear light, as modern games light, so one model's solid parts and its soft or see-through
        // ones (a trunk and its leaves, a body and its hair) are lit alike. A solid one keeps its light past white, for the tone map to ease; what blends
        // keeps the game's clamp, which its blends were made for; what's unlit keeps the colour the game drew it.
        const bool solid = classed.draw_class == DrawClass::Opaque || (classed.draw_class == DrawClass::Cutout && classed.rule != ClassRule::SoftEdges) ||
                           (classed.draw_class == DrawClass::Decal && material.blend == Blend::Opaque) || path_image_ != nullptr;
        if (object != nullptr && material.lit && scene_linear_ && drawing_to_ == TextureId::None && !drawing_interface_) {
            constants.flags |= kLinearLight | (solid ? kUnclipped : 0u) | (occluded ? kOccluded : 0u);
        }
        // What covers in the scene, lit or not (the towns' baked parts are unlit), solid or see-through, fogged in light, so one model's solid walls and
        // its see-through trunk and vines fog alike. Fog mixes towards its colour before the blend, so the same works on the screen holding the encoding.
        // What adds, takes away or darkens keeps the game's fog.
        const bool covers = (material.blend == Blend::Opaque || material.blend == Blend::Alpha) && classed.draw_class != DrawClass::Effect &&
                            classed.draw_class != DrawClass::Screen;
        if (host_.fog_in_light && covers && material.fogged && scene_linear_ && drawing_to_ == TextureId::None && !drawing_interface_) {
            constants.flags |= kFogInLight;
        }
        if (object != nullptr && textured && classed.draw_class == DrawClass::Cutout && CoverageOn()) {
            constants.flags |= kKeepCoverage;
        }
        // Water drawn from the linear screen carries what's behind it as it is, light past white too, for the tone map to ease.
        if (refracting_ && ScreenLinear()) {
            constants.flags |= kUnclipped;
        }
        // Real water is unlit water: its light slots carry its projection instead (ObjectConstants fill).
        constants.water_clarity = refracting_ && !material.lit && std::isfinite(clarity_now_) ? std::max(clarity_now_, 0.0f) : 0.0f;
        constants.water_flags = (planar ? kWaterPlanar | (reflection_linear_ ? kWaterReflectionLinear : 0u) : 0u) | (with_environment && environment_made_ ? kWaterEnvironment : 0u);
        if (material.writes_color) {
            NoteWritten();
        }
        if (host_.class_view) {
            std::ranges::copy(ClassColor(classed), constants.class_color);
        }
        constants.reactive = motion.reactive;
        constants.motion_flags = motion.flags;
        // Light of its own is the linear scene's, on the screen, linear or encoded for the game's blends, until the frame's finish.
        if (scene_linear_ && drawing_to_ == TextureId::None && !drawing_interface_) {
            const auto own = [](float share) { return std::isfinite(share) ? std::clamp(share, 0.0f, 64.0f) : 0.0f; };
            constants.emissive[0] = own(material.emissive.r);
            constants.emissive[1] = own(material.emissive.g);
            constants.emissive[2] = own(material.emissive.b);
        }
        vkCmdPushConstants(frame.commands, pipelines_.Layout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(constants), &constants);
        if (motion.role != MotionRole::None) {
            const std::array<float, 2> jitter = motion.world ? jitter_ : std::array<float, 2>{};
            vkCmdPushConstants(frame.commands, pipelines_.Layout(), VK_SHADER_STAGE_VERTEX_BIT, kJitterOffset, sizeof(jitter), jitter.data());
        }
    }

    // Where the frame before drew a mesh's vertices: its own buffer again for one that stands still, packed positions for an immediate mesh's that moved.
    struct Previous {
        VkBuffer     buffer = VK_NULL_HANDLE;
        VkDeviceSize offset = 0;
        VkDeviceSize stride = 0;
    };

    void RecordMesh(const MeshDraw &draw, const Classed &classed, std::size_t object, VkBuffer vertices, VkDeviceSize vertex_offset, VkBuffer indices, VkDeviceSize index_offset,
                    const Previous &previous) {
        Frame &frame = frames_[frame_index_];
        // Water drawn from what's behind it: on the scene's screen against the scene's depth, which it then reads. The screen's alpha isn't the water's:
        // only its own is. Its depth, if it writes any, is written after, by a second draw: the depth can't be written while it's read.
        const bool refract = draw.refracts && drawing_to_ == TextureId::None && !drawing_interface_ && !screen_on_interface_depth_ && !split_ &&
                             depth_read_view_ != VK_NULL_HANDLE;
        // A path's ground laid onto the ground under it, on the scene's screen against the scene's depth, which it reads: it finds the ground there
        // itself, so it's tested against no depth. Where its place in the eye's space isn't known, drawn where it is, as a soft decal.
        const bool project = !refract && Pathed(draw) && drawing_to_ == TextureId::None && !drawing_interface_ && !screen_on_interface_depth_ && !split_ &&
                             depth_read_view_ != VK_NULL_HANDLE && object < object_copies_.size() && (object_copies_[object].flags & kObjectPathDepth) != 0u;
        Material   refracted = draw.material;
        if (project) {
            refracted.depth_test = DepthTest::Always;
            refracted.depth_write = false;
        }
        // Water with a pattern of its own that can't be drawn from the screen here is its pattern, at the texture's own alpha.
        const bool pattern_alone = !refract && draw.water_pattern != TextureId::None && textures_.contains(draw.water_pattern);
        if (draw.refracts && !pattern_alone) {
            refracted.ignore_texture_alpha = true;
            refracted.missing_alpha = 1.0f;
            refracted.black_is_clear = false;
            refracted.depth_write = refracted.depth_write && !refract;
        }
        // Foliage's pre-pass (Run): its depth alone, then its colour tested against it, writing none.
        const Prepass prepass = refract || project ? Prepass::None : prepass_;
        const Material as_given = refracted;
        if (prepass == Prepass::Depth) {
            refracted.writes_color = false;
        } else if (prepass == Prepass::Colour) {
            refracted.depth_write = false;
        }
        const Material &material = refracted;
        water_planar_ = refract && object < reflects_.size() && reflects_[object] != 0;
        // Paths' ground drawn one after another (laid after the ground's own draws, OrderPlan) read the depth in one projection; anything else ends it.
        if (projecting_ && !project) {
            EndProjection();
        }
        if (refract) {
            BeginRefraction();
            if (!environment_made_) {
                MakeEnvironment(material);
            }
        }
        if (project && !projecting_) {
            BeginProjection();
        }
        // Where it can't be drawn from the screen as it stands (into a surface, after the split), from the last frame's picture, as the game's fallback was;
        // water with a pattern of its own, its pattern as it is.
        const bool      patterned = draw.refracts && draw.water_pattern != TextureId::None && textures_.contains(draw.water_pattern);
        const bool      textured = draw.refracts || material.albedo != TextureId::None;
        const Image    &image = refract ? haze_copy_ : patterned ? Current(draw.water_pattern) : draw.refracts ? Current(last_frame_) : Current(textured ? material.albedo : white_);
        water_pattern_ = refract && patterned ? &Current(draw.water_pattern) : nullptr;
        detail_image_ = Detailed(draw) ? &Current(draw.detail_normal) : nullptr;
        occlusion_image_ = Occluded(draw) ? &Current(draw.detail_occlusion) : nullptr;
        path_image_ = Pathed(draw) ? &Current(draw.path_map) : nullptr;
        if (material.writes_color) {
            BeforeWrite(false);
        }
        EnsureRendering();
        scene_depth_touched_ = scene_depth_touched_ || rendering_scene_depth_;
        VkDescriptorBufferInfo binding = {Objects().buffer, object * kObjectStride, sizeof(ObjectConstants)};
        // The pre-pass's depth the same vertex shader, jitter and all, as the colour after it, or EQUAL wouldn't hold.
        const MotionUse        motion = refract || project ? MotionUse{} : MotionFor(classed, as_given, draw.rebuilt);

        // Ground grass's thin blades are built from their records: no streams, the records bound instead (BindSurface).
        const bool pulled = grass_blades_mesh_ != MeshId::None && draw.mesh == grass_blades_mesh_;
        vkCmdBindPipeline(frame.commands, VK_PIPELINE_BIND_POINT_GRAPHICS,
                          pipelines_.For(material, false, true, drawing_interface_ && drawing_to_ == TextureId::None, motion.role, refract,
                                         pulled, project, prepass));
        Pipelines::SetDrawState(frame.commands, material);
        if (prepass == Prepass::Colour) {
            vkCmdSetDepthCompareOp(frame.commands, VK_COMPARE_OP_EQUAL);
        }
        const auto bind_vertices = [&](MotionRole role) {
            if (role != MotionRole::None) {
                const std::array<VkBuffer, 2>     buffers = {vertices, previous.buffer};
                const std::array<VkDeviceSize, 2> offsets = {vertex_offset, previous.offset};
                const std::array<VkDeviceSize, 2> strides = {sizeof(GpuVertex3D), previous.stride};
                vkCmdBindVertexBuffers2(frame.commands, 0, 2, buffers.data(), offsets.data(), nullptr, strides.data());
            } else {
                vkCmdBindVertexBuffers(frame.commands, 0, 1, &vertices, &vertex_offset);
            }
        };
        if (!pulled) {
            bind_vertices(motion.role);
        }
        vkCmdBindIndexBuffer(frame.commands, indices, index_offset, VK_INDEX_TYPE_UINT32);
        pulled_records_ = pulled ? vertices : VK_NULL_HANDLE;
        BindSurface(frame, material, textured, image, classed, &binding, nullptr, nullptr, false, motion);
        pulled_records_ = VK_NULL_HANDLE;
        detail_image_ = nullptr;
        occlusion_image_ = nullptr;
        path_image_ = nullptr;
        if (grass_mesh_ != MeshId::None && (draw.mesh == grass_mesh_ || draw.mesh == grass_blades_mesh_)) {
            // As many as grass.comp made.
            vkCmdDrawIndexedIndirect(frame.commands, draw.mesh == grass_mesh_ ? grass_draw_.buffer : grass_blades_draw_.buffer, 0, 1, sizeof(VkDrawIndexedIndirectCommand));
            return;
        }
        vkCmdDrawIndexed(frame.commands, draw.index_count, 1, draw.first_index, 0, 0);
        if (refract) {
            EndRefraction();
            if (draw.material.depth_write) {
                // The depth the game's water writes, so what's drawn after behind it stays hidden, as on the PS2: a second draw, of depth alone.
                Material depth_only = draw.material;
                depth_only.writes_color = false;
                EnsureRendering();
                const MotionUse depth_motion = MotionFor(classed, depth_only, draw.rebuilt);
                vkCmdBindPipeline(frame.commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.For(depth_only, false, true, false, depth_motion.role));
                Pipelines::SetDrawState(frame.commands, depth_only);
                bind_vertices(depth_motion.role);
                vkCmdBindIndexBuffer(frame.commands, indices, index_offset, VK_INDEX_TYPE_UINT32);
                BindSurface(frame, depth_only, false, Current(white_), classed, &binding, nullptr, nullptr, false, depth_motion);
                vkCmdDrawIndexed(frame.commands, draw.index_count, 1, draw.first_index, 0, 0);
            }
        }
    }

    // The area's own environment (step 10, slice 4b; the owner, 2026-11-15: "a cubemap made from the projection of each area"): the generic
    // environment's cube drawn from the camera's place, one face a frame, the tick's solid world and its sky drawn again into a small surface and
    // copied in, so it follows the area, the time of day and Georama's changes on its own. Without planar reflections only (with them, the cube fills
    // only what the mirror missed, and the sky's cube does). Characters aren't in it, nor water. Faces not drawn yet are the sky's (MakeEnvironment).
    // As the reflection, it's drawn as the game's surfaces are: lit by the game's own lights. Only on the linear scene, as the cube holds linear light.
    void RenderProbeFace(const Tick &tick, const std::vector<std::uint32_t> &plan) {
        if (planar_now_ || !ScreenLinear() || clarity_now_ <= 0.0f || !std::isfinite(clarity_now_)) {
            probe_faces_ = 0;
            return;
        }
        // Only where there's water, from the camera that sees it.
        std::int64_t water = -1;
        for (std::size_t index = 0; index < tick.meshes.size(); index++) {
            if (IsPlanarWater(tick.meshes[index]) || (tick.meshes[index].draw.refracts && !tick.meshes[index].draw.material.lit)) {
                water = static_cast<std::int64_t>(index);
                break;
            }
        }
        const std::size_t base = 2 * tick.meshes.size(); // after the tick's own constants and the reflection's
        if (water < 0 || base + tick.meshes.size() > kMostObjects) {
            probe_faces_ = 0; // a frame without water may be of another place: the next water's probe begins again
            return;
        }
        const Tick::MeshRecord &seen_by = tick.meshes[static_cast<std::size_t>(water)];
        Mat4                    eye_to_world{};
        if (!Invert(views_[seen_by.view], &eye_to_world)) {
            return;
        }
        const Vec3  place = {eye_to_world[12], eye_to_world[13], eye_to_world[14]};
        const float metre = host_.world_units_per_metre > 0.0f && std::isfinite(host_.world_units_per_metre) ? host_.world_units_per_metre : 1.0f;
        // Moved far since the last face, the faces drawn are of another place: begin again, the sky's standing in meanwhile.
        const float moved = std::hypot(place.x - probe_place_.x, place.y - probe_place_.y, place.z - probe_place_.z);
        if (moved > kProbeMoves * metre) {
            probe_faces_ = 0;
        }
        probe_place_ = place;
        const std::uint32_t face = probe_next_;
        probe_next_ = (probe_next_ + 1) % 6;
        PauseRendering();
        Frame                &frame = frames_[frame_index_];
        const VkCommandBuffer commands = frame.commands;
        CopiesDone(commands);
        if (probe_ == TextureId::None) {
            Placement placement;
            placement.width = placement.height = kEnvironmentSize;
            placement.logical_width = placement.logical_height = kEnvironmentSize;
            placement.scale_x = placement.scale_y = 1.0f;
            Image image = MakeSurfaceImage(placement, true, true);
            ClearNewSurface(commands, image);
            probe_ = static_cast<TextureId>(++next_texture_);
            textures_[probe_] = image;
        }
        const Image &image = textures_.at(probe_);
        // The face's eye: looking along the face's direction, its texels' s and t across and down, as sky_cube.comp's Direction has them.
        static constexpr std::array<std::array<Vec3, 3>, 6> kFaces = {{{{{0, 0, -1}, {0, -1, 0}, {1, 0, 0}}},
                                                                      {{{0, 0, 1}, {0, -1, 0}, {-1, 0, 0}}},
                                                                      {{{1, 0, 0}, {0, 0, 1}, {0, 1, 0}}},
                                                                      {{{1, 0, 0}, {0, 0, -1}, {0, -1, 0}}},
                                                                      {{{1, 0, 0}, {0, -1, 0}, {0, 0, 1}}},
                                                                      {{{-1, 0, 0}, {0, -1, 0}, {0, 0, -1}}}}};
        const auto &[across, down, forward] = kFaces[face];
        const auto  face_view = [&](const Vec3 &eye) {
            const auto row = [&](const Vec3 &axis) { return -(axis.x * eye.x + axis.y * eye.y + axis.z * eye.z); };
            return Mat4{across.x, down.x, forward.x, 0, across.y, down.y, forward.y, 0, across.z, down.z, forward.z, 0, row(across), row(down), row(forward), 1};
        };
        // A square quarter turn, reverse depth from a near of a tenth of a metre, as Noktus's projections go.
        const float near = 0.1f * metre;
        const Mat4  square = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, near, 0};
        auto *const objects = static_cast<std::uint8_t *>(Objects().mapped);
        std::vector<std::uint32_t> drawn;
        bool                       on_screen = true;
        for (const std::uint32_t command : plan) {
            if (const auto *draw_to = std::get_if<Tick::DrawTo>(&tick.commands[command])) {
                on_screen = draw_to->target == TextureId::None;
                continue;
            }
            const auto *mesh = std::get_if<Tick::Mesh>(&tick.commands[command]);
            if (mesh == nullptr || !on_screen || mesh->index >= object_copies_.size()) {
                continue;
            }
            const Tick::MeshRecord &record = tick.meshes[mesh->index];
            const bool              sky = tick.passes[command] == Pass::Sky;
            if (!Reflected(record, sky) || tick.passes[command] == Pass::Characters || (!sky && record.view != seen_by.view)) {
                continue;
            }
            // The sky around its own camera, the world around the water's.
            Mat4 its_eye{};
            if (!Invert(views_[record.view], &its_eye)) {
                continue;
            }
            ObjectConstants object = object_copies_[mesh->index];
            const Mat4      world = Multiply(record.draw.projection, object_worlds_[mesh->index]);
            const Mat4      mvp = Multiply(Multiply(square, face_view(Vec3{its_eye[12], its_eye[13], its_eye[14]})), world);
            std::memcpy(object.mvp, mvp.data(), sizeof(object.mvp));
            object.flags &= ~(kObjectInScene | kObjectPointLights | kObjectWater | kObjectClipped | kObjectContact);
            object.pixel[0] = 2.0f * image.scale_x / static_cast<float>(image.width) / 16.0f;
            object.pixel[1] = 2.0f * image.scale_y / static_cast<float>(image.height) / 16.0f;
            std::memcpy(objects + (base + mesh->index) * kObjectStride, &object, sizeof(object));
            drawn.push_back(mesh->index);
        }
        const VkClearColorValue       nothing = {{0.0f, 0.0f, 0.0f, 0.0f}};
        const VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(commands, image.image, VK_IMAGE_LAYOUT_GENERAL, &nothing, 1, &range);
        Barrier(commands, image.depth, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, 1, kDepthAspects);
        const VkClearDepthStencilValue far = {0.0f, 0};
        const VkImageSubresourceRange  depth_range = {kDepthAspects, 0, 1, 0, 1};
        vkCmdClearDepthStencilImage(commands, image.depth, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &far, 1, &depth_range);
        Barrier(commands, image.depth, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, 1, kDepthAspects);
        CopiesDone(commands);
        const bool first = first_pass_;
        drawing_to_ = probe_;
        first_pass_ = false;
        NoteHeld(probe_, true);
        for (const std::uint32_t index : drawn) {
            const Tick::MeshRecord &record = tick.meshes[index];
            if (!record.immediate) {
                const Mesh &mesh = meshes_.at(record.draw.mesh);
                RecordMesh(Faced(record), record.classed, base + index, mesh.vertices.buffer, 0, mesh.indices.buffer, 0, {mesh.vertices.buffer, 0, sizeof(GpuVertex3D)});
                continue;
            }
            if (!PlaceImmediate(tick, index)) {
                continue;
            }
            const PlacedImmediate &placed = placed_immediates_[index];
            RecordMesh(Faced(record), record.classed, base + index, frame.uploads.buffer, placed.vertex_offset, frame.uploads.buffer, placed.index_offset,
                       {frame.uploads.buffer, placed.vertex_offset, sizeof(GpuVertex3D)});
        }
        PauseRendering();
        drawing_to_ = TextureId::None;
        first_pass_ = first;
        NoteHeld(probe_, false);
        // The face is laid over the sky by its coverage at the frame's first water (MakeEnvironment), so what nothing was drawn in keeps the sky.
        probe_drawn_ = static_cast<std::int32_t>(face);
    }

    // A mesh as the probe draws it: a cube's faces are a mirror's turn of a camera's, so where the camera's isn't mirrored, culling turns round.
    MeshDraw Faced(const Tick::MeshRecord &record) const {
        MeshDraw draw = record.draw;
        const Mat4 clip = Multiply(record.projection, views_[record.view]);
        // The screen's x, y and depth's w rows, over the world's axes: their determinant's sign is the camera's hand.
        const auto at = [&](std::size_t row, std::size_t column) { return clip[column * 4 + row]; };
        const float hand = at(0, 0) * (at(1, 1) * at(3, 2) - at(1, 2) * at(3, 1)) - at(0, 1) * (at(1, 0) * at(3, 2) - at(1, 2) * at(3, 0)) +
                           at(0, 2) * (at(1, 0) * at(3, 1) - at(1, 1) * at(3, 0));
        if (hand > 0.0f) {
            draw.material.cull = draw.material.cull == Cull::Back ? Cull::Front : draw.material.cull == Cull::Front ? Cull::Back : draw.material.cull;
        }
        return draw;
    }

    // A mesh made anew each tick, placed in this frame's uploads once, for whichever draws it first: the sun's shadow, ambient occlusion's depth, the
    // reflection, the probe or the screen. False where the uploads are full, as the screen's draw would be dropped.
    bool PlaceImmediate(const Tick &tick, std::size_t index) {
        if (placed_immediates_[index].placed) {
            return true;
        }
        const Tick::MeshRecord   &record = tick.meshes[index];
        Frame                    &frame = frames_[frame_index_];
        auto *const               base_bytes = static_cast<std::uint8_t *>(frame.uploads.mapped);
        std::span<const Vertex3D> vertices = tick.Vertices(record.first_vertex, record.vertex_count);
        const std::int32_t        match = Moving() ? link_.meshes[index] : -1;
        if (match >= 0 && link_.blend[index] != 0) {
            const Tick::MeshRecord &earlier = before_->meshes[static_cast<std::size_t>(match)];
            BlendVertices(before_->Vertices(earlier.first_vertex, earlier.vertex_count), vertices, moment_->at, &blended_);
            vertices = blended_;
        }
        const auto         indices = tick.Indices(record);
        const VkDeviceSize vertex_bytes = vertices.size() * sizeof(GpuVertex3D);
        if (uploads_used_ + vertex_bytes + indices.size_bytes() + 16 + restoring_bytes_ > kUploadBytes) {
            return false;
        }
        const VkDeviceSize vertex_offset = uploads_used_;
        WriteVertices(reinterpret_cast<GpuVertex3D *>(base_bytes + vertex_offset), vertices);
        const VkDeviceSize index_offset = (vertex_offset + vertex_bytes + 3) & ~VkDeviceSize{3};
        std::memcpy(base_bytes + index_offset, indices.data(), indices.size_bytes());
        uploads_used_ = (index_offset + indices.size_bytes() + 15) & ~VkDeviceSize{15};
        placed_immediates_[index] = {true, vertex_offset, index_offset};
        return true;
    }

    // Up in the world for the generic environment: the scene's light's, or else the plane of the first water, or else the world's y.
    Vec3 EnvironmentUp(const Tick &tick) const {
        for (std::size_t index = 0; index < tick.meshes.size() && index < kMostObjects; index++) {
            const Tick::MeshRecord &record = tick.meshes[index];
            if (!record.draw.refracts) {
                continue;
            }
            const Vec3 &up = record.scene_light.up;
            if (up.x * up.x + up.y * up.y + up.z * up.z > 0.0f) {
                return up;
            }
            Plane plane;
            if (IsPlanarWater(record) && WaterPlane(tick, index, &plane)) {
                return plane.n;
            }
            break;
        }
        return {0.0f, 1.0f, 0.0f};
    }

    // The generic environment (step 10, slice 4a; sky_cube.comp): a small cube map of the sky, from the screen as drawn so far, just copied for the
    // water (haze_copy_), once a frame, at its first water.
    void MakeEnvironment(const Material &water) {
        const VkCommandBuffer commands = frames_[frame_index_].commands;
        // Whatever read it last frame is done. What it held is kept from its first making on: the probe's faces live on in it.
        VkImageMemoryBarrier2 faces_ready = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        faces_ready.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        faces_ready.srcAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        faces_ready.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        faces_ready.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
        faces_ready.oldLayout = environment_ready_ ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED;
        faces_ready.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        faces_ready.image = environment_.image;
        faces_ready.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 6};
        VkDependencyInfo faces_dependency = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        faces_dependency.imageMemoryBarrierCount = 1;
        faces_dependency.pImageMemoryBarriers = &faces_ready;
        vkCmdPipelineBarrier2(commands, &faces_dependency);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_.SkyCube());
        Material smooth;
        smooth.filter = Filter::Linear;
        smooth.wrap_u = smooth.wrap_v = Wrap::Clamp;
        const VkDescriptorImageInfo faces = {VK_NULL_HANDLE, environment_.faces, VK_IMAGE_LAYOUT_GENERAL};
        const VkDescriptorImageInfo copy = {pipelines_.SamplerFor(smooth), haze_copy_.view, VK_IMAGE_LAYOUT_GENERAL};
        // The probe's face drawn this frame, if one was, laid over the sky; otherwise the copy stands in, unread.
        const bool                  probed = probe_drawn_ >= 0 && probe_ != TextureId::None;
        const VkDescriptorImageInfo probe = {pipelines_.SamplerFor(smooth), probed ? textures_.at(probe_).view : haze_copy_.view, VK_IMAGE_LAYOUT_GENERAL};
        std::array<VkWriteDescriptorSet, 3> writes = {};
        writes[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[0].descriptorCount = 1;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[0].pImageInfo = &faces;
        writes[2] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[2].dstBinding = 2;
        writes[2].descriptorCount = 1;
        writes[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[2].pImageInfo = &probe;
        writes[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[1].dstBinding = 1;
        writes[1].descriptorCount = 1;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[1].pImageInfo = &copy;
        pipelines_.PushDescriptors()(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_.SkyCubeLayout(), 0, static_cast<std::uint32_t>(writes.size()), writes.data());
        SkyCubeConstants constants = {};
        constants.fog[0] = water.fog_color.r;
        constants.fog[1] = water.fog_color.g;
        constants.fog[2] = water.fog_color.b;
        const std::array<float, 4> frame = FrameOnTarget();
        std::ranges::copy(frame, constants.frame);
        constants.up[0] = environment_up_.x;
        constants.up[1] = environment_up_.y;
        constants.up[2] = environment_up_.z;
        constants.flags = ScreenLinear() ? kCopyLinear : 0u;
        // The faces the probe doesn't hold, and the one it drew this frame, laid over them.
        constants.probe_face = probed ? static_cast<std::uint32_t>(probe_drawn_) : 6u;
        constants.faces = (~probe_faces_ & 0x3Fu) | (probed ? 1u << probe_drawn_ : 0u);
        vkCmdPushConstants(commands, pipelines_.SkyCubeLayout(), VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), &constants);
        vkCmdDispatch(commands, (kEnvironmentSize + 7) / 8, (kEnvironmentSize + 7) / 8, 6);
        environment_ready_ = true;
        if (probed) {
            probe_faces_ |= 1u << probe_drawn_;
        }
        CopiesDone(commands); // the water reads it next
        environment_made_ = true;
    }

    // The frame on the target, 0 to 1: left, top, right, bottom. Letterboxed, the bars aren't the world.
    std::array<float, 4> FrameOnTarget() const {
        PixelRect frame = {0, 0, static_cast<std::int32_t>(target_width_), static_cast<std::int32_t>(target_height_)};
        if (fit_ == FrameFit::Letterbox) {
            frame = Both(frame, PlaceClip(target_, {0.0f, 0.0f, frame_.width, frame_.height}));
        }
        const float across = static_cast<float>(std::max(target_width_, 1u));
        const float down = static_cast<float>(std::max(target_height_, 1u));
        return {static_cast<float>(frame.left) / across, static_cast<float>(frame.top) / down, static_cast<float>(frame.right) / across,
                static_cast<float>(frame.bottom) / down};
    }

    // Before water drawn from what's behind it (MeshDraw::refracts): the screen as drawn so far copied, and the scene's depth made readable, attached
    // read-only, while it's drawn. Water drawn one after another (a town's river, a tile at a time) shares the copy taken before the first: a copy
    // each would cost a whole screen's copy a tile, and each tile would see the water drawn before it, tinted twice along their borders.
    void BeginRefraction() {
        FlushFlames();
        PauseRendering();
        const VkCommandBuffer commands = frames_[frame_index_].commands;
        if (!refraction_copy_fresh_ || haze_copy_.width != target_width_ || haze_copy_.height != target_height_) {
            CopiesDone(commands); // the screen, just drawn, is read
            MakeWorkImage(commands, haze_copy_, target_width_, target_height_, VK_IMAGE_USAGE_TRANSFER_DST_BIT);
            VkImageCopy copy = {};
            copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.extent = {target_width_, target_height_, 1};
            vkCmdCopyImage(commands, target_.image, VK_IMAGE_LAYOUT_GENERAL, haze_copy_.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
            refraction_copy_linear_ = ScreenLinear();
            refraction_copy_fresh_ = true;
        }
        CopiesDone(commands);
        Barrier(commands, depth_image_, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT, 1, kDepthAspects);
        refracting_ = true;
    }

    // Before a path's ground laid onto the ground (MeshDraw::path_map): the scene's depth made readable, attached read-only, while it's drawn.
    void BeginProjection() {
        FlushFlames();
        PauseRendering();
        const VkCommandBuffer commands = frames_[frame_index_].commands;
        CopiesDone(commands);
        Barrier(commands, depth_image_, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT, 1, kDepthAspects);
        projecting_ = true;
    }

    void EndProjection() {
        PauseRendering();
        Barrier(frames_[frame_index_].commands, depth_image_, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, 1, kDepthAspects);
        projecting_ = false;
    }

    void EndRefraction() {
        PauseRendering();
        Barrier(frames_[frame_index_].commands, depth_image_, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, 1, kDepthAspects);
        refracting_ = false;
    }

    // earlier: where the frame before drew each vertex, when that isn't where it is now.
    void Record2D(const Tick &tick, const Tick::FlatRecord &draw, std::span<const Vertex2D> v, std::span<const Vertex2D> earlier = {}) {
        Frame             &frame = frames_[frame_index_];
        const Material    &material = draw.material;
        const bool         textured = material.albedo != TextureId::None;
        const Image       &image = Current(textured ? material.albedo : white_);
        if (material.writes_color) {
            BeforeWrite(false);
        }
        EnsureRendering();
        scene_depth_touched_ = scene_depth_touched_ || rendering_scene_depth_;
        const bool         lines = draw.primitive == Primitive2D::Lines || draw.primitive == Primitive2D::LineStrip;
        // Only on the screen does anything follow the interface size and the window's edges.
        const bool  on_screen = drawing_to_ == TextureId::None;
        const bool  anchored = on_screen && (draw.anchor.x != 0 || draw.anchor.y != 0);
        Placement   place = Drawing();
        AnchorShift shift;
        if (on_screen && (draw.follows_interface_size || anchored)) {
            place = InterfacePlacement(Drawing(), tick.layout.interface_scale);
        }
        if (anchored) {
            shift = PlaceAnchor(Drawing(), place, draw.anchor);
        }
        const auto expand = [&](std::span<const Vertex2D> points, std::vector<GpuVertex> &out) {
            out.reserve(points.size() * 2);
            const auto add = [&](const Vertex2D &vertex) { out.push_back(ToGpu(vertex, image, textured, place, shift)); };
            const auto add_corners = [&](const std::array<Vertex2D, 4> &quad) {
                add(quad[0]);
                add(quad[1]);
                add(quad[2]);
                add(quad[0]);
                add(quad[2]);
                add(quad[3]);
            };
            const auto add_rectangle = [&](const std::array<Vertex2D, 4> &quad) {
                if (anchored || (draw.layer != Layer2D::Window && draw.layer != Layer2D::Cover)) { // a piece of the HUD is never the frame's cover
                    add_corners(quad);
                    return;
                }
                const PlacedQuads placed = PlaceQuads(quad, draw.layer, place, textured ? &image : nullptr);
                for (const std::array<Vertex2D, 4> &piece : placed.Placed()) {
                    add_corners(piece);
                }
            };
            switch (draw.primitive) {
                case Primitive2D::Triangles:
                case Primitive2D::Lines:
                    for (const Vertex2D &vertex : points) {
                        add(vertex);
                    }
                    break;
                case Primitive2D::LineStrip:
                    for (std::size_t i = 0; i + 1 < points.size(); i++) {
                        add(points[i]);
                        add(points[i + 1]);
                    }
                    break;
                case Primitive2D::TriangleFan:
                    for (std::size_t i = 1; i + 1 < points.size(); i++) {
                        add(points[0]);
                        add(points[i]);
                        add(points[i + 1]);
                    }
                    break;
                case Primitive2D::TriangleStrip:
                    // Four corners in strip order may be a rectangle for a layer to place.
                    if (std::array<Vertex2D, 4> quad; StripRectangle(points, draw.layer, &quad)) {
                        add_rectangle(quad);
                        break;
                    }
                    for (std::size_t i = 0; i + 2 < points.size(); i++) {
                        add(points[i]);
                        add(points[i + 1]);
                        add(points[i + 2]);
                    }
                    break;
                case Primitive2D::Quads:
                    for (std::size_t i = 0; i + 3 < points.size(); i += 4) {
                        add_rectangle({points[i], points[i + 1], points[i + 2], points[i + 3]});
                    }
                    break;
            }
        };
        std::vector<GpuVertex> out;
        expand(v, out);
        const VkDeviceSize bytes = out.size() * sizeof(GpuVertex);
        if (out.empty()) {
            return;
        }
        if (vertex_used_ + bytes > kVertexBytes) {
            dropped_++;
            return;
        }
        std::memcpy(static_cast<std::uint8_t *>(frame.vertices.mapped) + vertex_used_, out.data(), bytes);

        const MotionUse motion = MotionFor(draw.classed, material);
        vkCmdBindPipeline(frame.commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.For(material, lines, false, drawing_interface_ && drawing_to_ == TextureId::None, motion.role));
        Pipelines::SetDrawState(frame.commands, material);
        if (lines) {
            // A line a pixel of the window wide, however much larger the picture is drawn, or supersampling would thin and dim it.
            const float scale = static_cast<float>(drawing_to_ == TextureId::None ? Drawing().width : target_width_) / static_cast<float>(std::max(out_width_, 1u));
            vkCmdSetLineWidth(frame.commands, std::clamp(scale, 1.0f, gpu_.WidestLine()));
        }
        if (motion.role != MotionRole::None) {
            // Standing still, a draw is its own earlier place. Placed the same way, the earlier vertices come out as many, unless a layer cut them up otherwise.
            const VkDeviceSize vertex_offset = vertex_used_;
            vertex_used_ += bytes;
            VkDeviceSize earlier_offset = vertex_offset;
            if (!earlier.empty() && motion.role == MotionRole::Writes) {
                std::vector<GpuVertex> before;
                expand(earlier, before);
                if (before.size() == out.size() && vertex_used_ + bytes <= kVertexBytes) {
                    std::memcpy(static_cast<std::uint8_t *>(frame.vertices.mapped) + vertex_used_, before.data(), bytes);
                    earlier_offset = vertex_used_;
                    vertex_used_ += bytes;
                }
            }
            const std::array<VkBuffer, 2>     buffers = {frame.vertices.buffer, frame.vertices.buffer};
            const std::array<VkDeviceSize, 2> offsets = {vertex_offset, earlier_offset};
            const std::array<VkDeviceSize, 2> strides = {sizeof(GpuVertex), sizeof(GpuVertex)};
            vkCmdBindVertexBuffers2(frame.commands, 0, 2, buffers.data(), offsets.data(), nullptr, strides.data());
        } else {
            vkCmdBindVertexBuffers(frame.commands, 0, 1, &frame.vertices.buffer, &vertex_used_);
            vertex_used_ += bytes;
        }

        // An anchored draw can slide past its frame to hide, so that moved frame bounds it, and the wider window doesn't show it. Others keep lines on the frame's pixels.
        Placement moved = place;
        moved.offset_x += shift.x;
        moved.offset_y += shift.y;
        PixelRect limit = {};
        if (anchored) {
            Placement frame = moved;
            frame.extends_x = frame.extends_y = false;
            limit = PlaceClip(frame, {0.0f, 0.0f, frame_.width, frame_.height});
        } else if (lines) {
            limit = PlaceLines(place, v);
        }
        BindSurface(frame, material, textured, image, draw.classed, nullptr, anchored || lines ? &limit : nullptr, draw.anchor.moves_clip ? &moved : &place, draw.over_the_window, motion);
        vkCmdDraw(frame.commands, static_cast<std::uint32_t>(out.size()), 1, 0, 0);
    }

    void CreateFrames() {
        for (Frame &frame : frames_) {
            VkCommandBufferAllocateInfo allocate = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
            allocate.commandPool = gpu_.Pool();
            allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            allocate.commandBufferCount = 1;
            Check(vkAllocateCommandBuffers(gpu_.Device(), &allocate, &frame.commands), "vkAllocateCommandBuffers");
            VkFenceCreateInfo fence = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
            fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
            Check(vkCreateFence(gpu_.Device(), &fence, nullptr, &frame.done), "vkCreateFence");
            VkSemaphoreCreateInfo semaphore = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            Check(vkCreateSemaphore(gpu_.Device(), &semaphore, nullptr, &frame.acquired), "vkCreateSemaphore");
            if (gpu_.TimestampBits() != 0) {
                VkQueryPoolCreateInfo timestamps = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
                timestamps.queryType = VK_QUERY_TYPE_TIMESTAMP;
                timestamps.queryCount = kMostTimestamps;
                Check(vkCreateQueryPool(gpu_.Device(), &timestamps, nullptr, &frame.timestamps), "vkCreateQueryPool");
            }
        }
    }

    VulkanHost                            host_;
    FrameSize                             frame_;
    Gpu                                   gpu_;
    Pipelines                             pipelines_;
    std::array<Frame, kFramesInFlight>    frames_;
    std::uint32_t                         frame_index_ = 0;
    std::uint32_t                         image_index_ = 0;
    std::uint32_t                         target_width_ = 0;
    std::uint32_t                         target_height_ = 0;
    Image                                 target_;
    VkDeviceSize                          vertex_used_ = 0;
    VkDeviceSize                          uploads_used_ = 0;
    VkImage                               depth_image_ = VK_NULL_HANDLE;
    VmaAllocation                         depth_allocation_ = VK_NULL_HANDLE;
    VkImageView                           depth_view_ = VK_NULL_HANDLE;
    TextureId                             drawing_to_ = TextureId::None;   // while playing
    TextureId                             recording_to_ = TextureId::None; // while the game describes a tick
    TextureId                             last_frame_ = TextureId::None;
    Image                                 older_frame_; // the finished picture before last_frame_'s
    bool                                  rendering_ = false;
    bool                                  in_tick_ = false;
    Pass                                  pass_ = Pass::Screen; // game thread: kept from tick to tick until the game names another
    std::vector<PassStretch>              last_passes_;         // game thread
    std::uint64_t                         reported_late_pipelines_ = 0; // with hand_lock_
    bool                                  playing_ = false;
    bool                                  frame_unfinished_ = false; // begun on the GPU's fence and semaphores, and not submitted
    std::array<Tick, 4>                   ticks_;
    Tick                                 *tick_ = &ticks_[0];   // being described
    Tick                                 *newest_ = &ticks_[1]; // the last played
    Tick                                 *before_ = &ticks_[2]; // the one before that
    Tick                                 *spare_ = &ticks_[3];  // free for the game's next tick, when paced
    Tick                                 *pending_ = nullptr;   // handed over and not yet played
    std::uint64_t                         serial_ = 0;           // the last tick's serial
    // With motion: what each frame drew, kept for the next to find where things were. Render thread.
    struct History {
        std::uint64_t              serial = 0;  // the tick it played; 0 for none
        std::vector<Mat4>          clips;       // per mesh record: object to clip, as drawn
        std::vector<std::uint8_t>  drawn;       // per mesh record: whether clips holds it
        std::vector<Mat4>          views;       // per view, as placed
        std::vector<std::uint32_t> first_position; // per mesh record, into positions, for an immediate mesh's vertices as drawn
        std::vector<std::uint32_t> position_count;
        std::vector<std::uint32_t> pose_first;     // per mesh update, into positions, for what the mesh held there as drawn
        std::vector<std::uint32_t> pose_count;
        std::vector<Vec3>          positions;
        std::vector<std::uint32_t> joint_first;    // per mesh update that posed a skinned mesh, into joints, for the pose as drawn
        std::vector<std::uint32_t> joint_count;
        std::vector<Mat4>          joints;
        std::vector<std::uint32_t> morph_first;    // and the morph targets it weighed
        std::vector<std::uint32_t> morph_count;
        std::vector<MorphWeight>   morphs;
    };
    enum class Follows : std::uint8_t { Nothing, SameTick, NextTick };
    std::array<History, 2>                history_;          // the frame being drawn, and the one before
    std::size_t                           history_now_ = 0;
    Follows                               follows_ = Follows::Nothing; // how this frame follows the one before
    bool                                  starts_tick_ = false;        // this frame is the first of its tick
    bool                                  frame_continues_ = false;    // the last frame drawn followed the one before it
    std::optional<Pass>                   playing_pass_;               // render thread: the pass of the command being played
    std::vector<Vertex3D>                 earlier_pose_;               // render thread: a pose as the frame shown before drew it
    bool                                  keeps_history_ = false;      // this frame counts, and is kept for the next to follow
    Mat4                                 *frame_clips_ = nullptr;      // the frame's history, which workers fill in place
    std::uint8_t                         *frame_drawn_ = nullptr;
    Image                                 motion_image_;
    Image                                 reactive_image_;
    std::atomic<AntiAliasing>             anti_aliasing_ = AntiAliasing::Off;
    bool                                  motion_ = false;        // render thread: frames write motion
    bool                                  taa_ = false;           // render thread: this frame is resolved by TAA
    bool                                  smaa_ = false;          // render thread: this frame is anti-aliased by SMAA
    bool                                  fsr_on_ = false;        // render thread: this frame is anti-aliased by FSR
    Fsr                                   fsr_{gpu_, pipelines_.Cache(), pipelines_.PushDescriptors()}; // render thread, once made
    std::atomic<bool>                     fsr_ready_ = false;     // FSR's pipelines are made and the GPU can run them
    Image                                 fsr_output_;            // what FSR gives back, before it's laid over the screen
    double                                fsr_last_ = 0.0;        // render thread: when FSR last ran (Now)
    Image                                 smaa_edges_;            // SMAA's images between its passes, and its result before it's copied to the screen
    Image                                 smaa_weights_;
    Image                                 smaa_result_;
    TextureId                             smaa_area_ = TextureId::None; // SMAA's tables, with motion's pipelines
    TextureId                             smaa_search_ = TextureId::None;
    std::array<Image, 2>                  taa_history_;           // TAA's resolves: the one being written, and the last that counted
    std::uint32_t                         taa_now_ = 0;           // render thread: which of taa_history_ this frame writes
    AntiAliasing history_holds_ =
        AntiAliasing::Off; // render thread: what the other of taa_history_
                           // holds of the frame that counted last: TAA's
                           // resolve, or nothing
    std::uint32_t                         jitter_phase_ = 0;      // render thread
    std::array<float, 2> jitter_ =
        {}; // render thread: this frame's, in clip space
    VkImageView                           depth_read_view_ = VK_NULL_HANDLE; // the scene's depth alone, for TAA, where the GPU can sample it
    std::mutex                            gpu_lock_;
    std::mutex                            drawing_lock_;         // before gpu_lock_
    mutable std::mutex                    hand_lock_;
    std::condition_variable               hand_changed_;
    std::thread                           render_thread_;
    std::atomic<PresentMode>              present_mode_;
    std::atomic<DisplayOutput>            display_output_;
    std::atomic<float>                    paper_white_;
    std::atomic<float>                    peak_brightness_;
    std::mutex                            patches_lock_; // nothing is taken under it
    std::mutex                            gpu_times_lock_; // nothing is taken under it
    std::uint64_t                         gpu_frames_ = 0; // these with gpu_times_lock_, from the frames timed since the last report
    double                                gpu_frame_ = 0.0;
    double                                gpu_worst_ = 0.0;
    double                                gpu_finish_ = 0.0;
    std::array<double, static_cast<std::size_t>(Pass::Count)> gpu_pass_{};
    std::array<double, 4>                 gpu_before_{}; // the sun's shadows, occlusion, reflection, the probe's face (kShadowsSpan on)
    std::vector<HdrPatch>                 patches_;
    std::atomic<double>                   frame_limit_;
    double                                measuring_since_ = 0.0; // render thread: when a limit began waiting for the refresh to be measured
    std::atomic<int>                      anisotropy_;
    double                                next_frame_due_ = 0.0; // render thread
    double                                limit_followed_ = 0.0; // render thread
    bool                                  skip_check_ = true;     // under hand_lock_
    std::uint64_t                         frames_since_check_ = 0; // under hand_lock_: frames whose showing was seen, which is what a check has to go on
    mutable std::mutex                    depth_lock_;           // taken alone, for as long as an answer takes to copy
    std::array<std::optional<float>, kDepthReads> depth_results_;
    bool                                  stop_ = false;
    bool                                  game_waiting_ = false;
    std::exception_ptr                    failure_;
    DisplayClock                          display_;
    TickClock                             tick_clock_;
    double                                draw_time_ = 0.002;
    double                                frame_work_ = 0.0;
    double                                frame_wait_ = 0.0;
    double                                lock_free_ = 0.0;      // the render thread's, since the last frame or tick asked
    double                                tick_work_ = 0.0;
    double                                link_work_ = 0.0;
    double                                link_seconds_ = 0.0; // set on a worker, read once it's finished
    bool                                  linking_ = false;
    std::vector<std::array<float, 2>>     object_pixels_;
    // Each of the tick's meshes: 1 where it's a plant wholly off the screen this frame (FillObject), so the screen's passes leave it undrawn. Each written by
    // one worker alone.
    mutable std::vector<std::uint8_t>     culled_;
    double                                last_shown_ = 0.0;
    double                                last_seen_ = 0.0; // when the last frame waited for was seen, or 0 if it wasn't
    std::uint64_t                         last_seen_id_ = 0;
    std::uint64_t                         submit_serial_ = 0;
    struct GpuTook {
        std::uint64_t serial = 0;
        std::uint64_t present = 0;
        double        submitted = 0.0;
        double        handed = 0.0;
        double        acquire_wait = 0.0;
        double        fence_wait = 0.0;
        double        seconds = -1.0; // less than 0 where it wasn't timed
        double        ended = 0.0;    // when its GPU work ended, on the host's clock, or 0 where that can't be told
    };
    std::array<GpuTook, 32>               gpu_took_{}; // each frame sent to the GPU, as collected, by its serial (under gpu_times_lock_)
    double                                gpu_queued_ = 0.0;      // milliseconds frames waited after sending before the GPU began them (under gpu_times_lock_)
    double                                gpu_queued_most_ = 0.0;
    std::uint64_t                         gpu_queued_frames_ = 0;
    double                                gpu_clock_at_ = 0.0;    // when the GPU's counter was last read beside the host's clock, or 0 (under gpu_lock_, as CollectGpuTimes)
    std::atomic<bool>                     gpu_clock_read_{false}; // whether it has been, for reports
    std::uint64_t                         gpu_clock_ticks_ = 0;   // and what it read
    std::uint32_t                         gpu_clock_age_ = 0;     // frames collected since
    std::uint64_t                         gpu_newest_ = 0;   // the newest serial collected (under gpu_times_lock_)
    std::uint64_t                         gpu_followed_ = 0; // serials FollowGpuEnds has gone past (render thread, as what follows)
    double                                gpu_free_ = 0.0;   // when the GPU finished the last of them, near enough
    struct ShownEnd {
        std::uint64_t id = 0; // the present
        double        handed = 0.0;
        double        acquire_wait = 0.0;
        double        fence_wait = 0.0;
        double        gpu_end = 0.0;
    };
    std::array<ShownEnd, 16>              shown_ends_{};
    std::uint64_t                         shown_followed_ = 0; // the newest present among them
    struct LateFrame {
        std::uint64_t id = 0;
        double        meant = 0.0;
    };
    std::array<LateFrame, 8>              late_waiting_{}; // late frames sent in time, waiting for their GPU time
    std::size_t                           late_waiting_count_ = 0;
    std::uint64_t                         late_sent_ = 0;    // since the last report, missed frames sent after their refresh
    std::uint64_t                         late_window_ = 0;  // only for waiting for the window's image
    std::uint64_t                         late_done_ = 0;    // sent in time, but their GPU work ended after it
    std::uint64_t                         late_in_time_ = 0; // both in time
    double                                least_spare_ = 0.0;
    PaceReport                            pace_;
    PaceReport                            reported_;
    int                                   frames_ahead_ = 1;
    std::uint64_t                         missed_at_check_ = 0;
    std::atomic<bool>                     interpolate_ = true;
    std::atomic<std::uint64_t>            frames_shown_ = 0;
    int                                   clean_checks_ = 0;
    bool                                  backed_off_ = false;
    int                                   clean_checks_needed_ = kFirstCleanChecks;
    std::uint64_t                         presented_before_swapchain_ = 0; // ids up to this belong to a swapchain that's gone
    std::uint64_t                         reported_id_ = 0;
    std::vector<float>                    intervals_;
    std::uint64_t                         present_id_ = 0;
    bool                                  showing_ = false;
    bool                                  forget_places_ = false;
    std::map<TextureId, TextureFacts>     known_textures_;
    std::map<MeshId, MeshFacts>           known_meshes_;
    bool                                  step_open_ = false; // game thread: the tick's last step hasn't ended
    std::vector<StepReport>               last_steps_;        // game thread
    std::map<std::tuple<Pass, DrawClass, const char *>, std::uint64_t> class_tally_; // game thread
    FrameLayout                           layout_;      // as the game last said
    std::atomic<float>                    render_scale_ = 1.0f;   // set on the game's thread
    std::uint32_t                         window_width_ = 0;      // game thread: the window's size, which the picture is the render scale times
    std::uint32_t                         window_height_ = 0;
    std::uint32_t                         shaped_window_width_ = 0; // as the last tick handed over will leave it
    std::uint32_t                         shaped_window_height_ = 0;
    std::uint32_t                         out_width_ = 0;         // render thread: the window's size for the picture being drawn, which reads are made at
    std::uint32_t                         out_height_ = 0;
    std::uint32_t                         wanted_width_ = 0;
    std::uint32_t                         wanted_height_ = 0;
    std::uint32_t                         shaped_width_ = 0; // as the last tick handed over will leave it
    std::uint32_t                         shaped_height_ = 0;
    FrameFit                              shaped_fit_ = FrameFit::Fill;
    FrameFit                              fit_ = FrameFit::Fill; // as the images are now
    std::map<TextureId, SurfaceDesc>      surface_descs_;
    Workers                               workers_;
    MotionTracker                         tracker_;
    TickLink                              link_;
    bool                                  linked_ = false;
    TickRewrites                          rewrites_;
    bool                                  rewrites_known_ = false;
    VkDeviceSize                          restoring_bytes_ = 0; // kept in the uploads for putting poses back
    const Moment                         *moment_ = nullptr; // while playing a frame between ticks
    std::vector<Mat4>                     views_;
    std::vector<std::optional<Mat4>>      carries_;
    std::vector<std::optional<Mat4>>      earlier_carries_; // render thread, with motion: carries to the frame before's cameras, by scene
    std::vector<Vertex2D>                 earlier_carried_;
    std::vector<Vertex3D>                 blended_;
    std::vector<Mat4>                     blended_joints_; // render thread: a skinned mesh's joints between two ticks' poses
    std::vector<MorphWeight>              blended_morphs_; // and the morph targets it weighs
    std::vector<Vertex2D>                 carried_;
    std::map<TextureId, Twin>             twins_;
    std::int32_t                          scene_ = -1;
    std::map<TextureId, std::int32_t>     target_scenes_;
    std::unordered_set<TextureId>         screen_pictures_; // game thread: surfaces given a picture of the screen (grabbed, copied or drawn from one), until they're freed or wholly copied over from a plain picture: some are filled one tick and drawn from the next
    std::map<TextureId, int>              doomed_textures_; // and the ticks to wait
    std::vector<TextureId>                uncleared_textures_; // textures and surfaces made since the last frame began
    struct PendingFill {
        Buffer        staging;
        VkBuffer      target = VK_NULL_HANDLE;
        VkDeviceSize  bytes = 0;
    };
    std::vector<PendingFill>              fills_; // meshes' buffers in the GPU's own memory, still to be copied into (Fill), under gpu_lock_
    std::vector<TextureId>                uncleared_depths_;   // surfaces' depth made since the last frame began
    std::map<MeshId, int>                 doomed_meshes_;
    std::vector<Image>                    unused_images_;  // the GPU has finished with them
    std::vector<Buffer>                   unused_buffers_;
    bool                                  has_picture_ = false;
    Image                                 shown_;              // the picture last shown new, when frames are limited
    bool                                  has_shown_ = false;
    PresentSchedule                       schedule_;           // render thread
    struct {
        bool          ready = false;
        double        lead = 0.0;
        std::uint64_t missed = 0;
    } schedule_seen_; // what reports see of it: hand_lock_
    double                                aimed_at_ = 0.0;     // render thread: when this frame should be seen, or 0 for no particular time
    double                                present_clock_offset_ = 0.0; // render thread: from the clock frames are timed on to this one
    bool                                  present_clock_known_ = false;
    double                                next_clock_reading_ = 0.0;
    std::size_t                           reports_awaited_ = 0; // render thread
    double                                first_timed_frame_ = 0.0; // render thread: on this swapchain
    std::vector<ShownFrame>               shown_frames_;       // render thread
    bool                                  keep_shown_ = false; // render thread
    bool                                  new_picture_ = true; // render thread: whether this refresh brings one
    bool                                  spaced_by_clock_ = false; // render thread: a limit found frames shown as they finish
    std::atomic<std::uint64_t>            dropped_ = 0;
    Image                                 scratch_;
    bool                                  first_pass_ = true;
    OrderPlan                             order_; // render thread: the order the tick being played is played in
    Image                                 interface_;                 // the interface's own target, the window's size
    Image                                 window_;                    // with the picture drawn at another size than the window's: the window's, the scene scaled into it at the split
    VkImage                               window_depth_image_ = VK_NULL_HANDLE; // its depth, carried from the scene's when a draw after the split first needs it
    VmaAllocation                         window_depth_allocation_ = VK_NULL_HANDLE;
    VkImageView                           window_depth_view_ = VK_NULL_HANDLE;
    bool                                  scaled_ = false;            // the picture is drawn at another size than the window's
    float                                 taa_mip_bias_ = 0.0f;       // this frame: the world's textures' mip bias under TAA
    bool                                  split_ = false;             // while playing: the scene is scaled into window_, which is the screen from here (Split)
    bool                                  window_depth_ready_ = false; // while playing: window_'s depth holds the scene's
    bool                                  last_drawn_in_one_ = false; // the last frame went out in one draw (OutputInOne): target_ and interface_ hold it apart
    bool                                  held_layered_ = false;   // and the interface's target holds something of it
    float                                 held_sharpen_ = 0.0f;    // its scaling's sharpen
    bool                                  reading_in_one_ = false; // a moment drawn to be read (Read) goes out as OutputInOne would, held for the read
    bool                                  finished_on_window_ = false; // the last frame finished on window_, which holds the picture
    bool                                  drawing_interface_ = false; // while playing: interface draws are going into it
    bool                                  interface_holds_ = false;   // while playing: it holds what hasn't been laid on the screen yet
    bool                                  interface_holds_own_ = false; // and some of it is the interface's own, not only pictures of the screen
    const Image                          *water_pattern_ = nullptr;   // while playing: the pattern of the water being drawn from what's behind it, if it has one
    std::vector<FireConstants>            fires_placed_;               // render thread: the fires of a DrawFires being drawn
    bool                                  refracting_ = false;        // while playing: water drawn from what's behind it, the scene's depth attached read-only
    bool                                  projecting_ = false;        // while playing: a path's ground laid onto the ground, the scene's depth attached read-only
    bool                                  refraction_copy_fresh_ = false;  // while playing: haze_copy_ holds the screen as it stands, for the next water in a run
    bool                                  refraction_copy_linear_ = false; // and whether it was copied holding linear light
    bool                                  scene_linear_ = false;      // while playing: the frame is in linear light, not yet finished (FinishScene)
    bool                                  scene_encoded_ = false;     // while playing, before the finish: the screen holds the display's encoding for the game's own effects (EnterEncoding)
    bool                                  frame_hdr_ = false;         // while playing: the frame goes to an HDR window, so its finish leaves light past white
    bool                                  scene_fog_known_ = false;   // while playing: a fogged mesh has been drawn on the screen this frame (NoteSceneFog)
    bool                                  scene_projection_known_ = false; // while playing: a mesh has been drawn on the screen this frame, giving scene_unproject_w_
    std::array<Image, 8>                  bloom_;                     // bloom's pyramid, made when first wanted
    std::array<Image, 2>                  focus_half_;                // depth of field's half-size pictures, made when first wanted
    Image                                 haze_copy_;                 // heat haze's and fires' heat's copy of the screen, made when first wanted
    TextureId                             reflection_ = TextureId::None; // water's planar reflection, half the screen's size, made when first wanted (RenderReflection)
    std::vector<std::uint8_t>             reflects_;                  // for each mesh this frame: water whose plane the reflection was drawn in
    bool                                  reflection_linear_ = false; // the reflection holds linear light
    std::int64_t                          reflection_water_ = -1;     // this frame: the water whose plane is reflected, or none
    Plane                                 reflection_plane_;
    mutable std::vector<ObjectConstants>  object_copies_;             // with planar reflections: each mesh's constants as written, kept where the CPU reads fast
    bool                                  water_planar_ = false;      // the water being drawn reads the planar reflection
    std::atomic<bool>                     planar_{true};              // SetPlanarReflections, from any thread
    bool                                  planar_now_ = true;         // this frame's, taken as it begins
    std::atomic<std::uint32_t>            shadow_size_wanted_{kShadowSize}; // the quality settings, from any thread (TakeQualitySettings)
    std::atomic<bool>                     occlusion_wanted_{true};
    std::atomic<float>                    bloom_wanted_{0.0f};
    std::atomic<float>                    clarity_wanted_{0.0f};
    std::atomic<std::uint32_t>            lights_wanted_{kMostPointLights};
    std::uint32_t                         shadow_size_ = kShadowSize; // and this frame's
    bool                                  occlusion_now_ = true;
    float                                 bloom_now_ = 0.0f;
    float                                 clarity_now_ = 0.0f;
    std::uint32_t                         lights_now_ = kMostPointLights;
    static constexpr std::uint32_t        kEnvironmentSize = 32;      // the generic environment's faces, texels a side
    EnvironmentMap                        environment_;               // the generic environment (MakeEnvironment), made at the frame's first water
    bool                                  environment_made_ = false;  // this frame
    Vec3                                  environment_up_{0.0f, 1.0f, 0.0f};
    TextureId                             probe_ = TextureId::None;   // the area's probe: one face of the cube drawn a frame (RenderProbeFace)
    std::uint32_t                         probe_next_ = 0;            // the face it draws next
    std::uint32_t                         probe_faces_ = 0;           // the faces of the cube it holds, a bit each; the rest are the sky's
    Vec3                                  probe_place_;               // where it last drew from
    bool                                  environment_ready_ = false; // the cube has been laid out for use (MakeEnvironment): what it holds is kept
    std::int32_t                          probe_drawn_ = -1;          // the face the probe drew this frame, for MakeEnvironment to lay over the sky
    static constexpr float                kProbeMoves = 5.0f;         // metres the camera can move before the probe's faces are of another place
    struct HeatPlaced {
        HeatConstants constants;
        VkRect2D      scissor{};
    };
    static constexpr float                kGlowLeastPixels = 1.5f;    // the smallest a glow's radius is drawn, in bloom's first level's pixels
    // The smallest a flame's half width is drawn into the frame's glows, in bloom's first level's pixels: its torn edge and tongues, a fifth of that
    // and less, would otherwise fall between the pixels as it moved, its glow brightening and dimming by two thirds at a glow's least (1.5), and by
    // under a tenth from 5 (tests/fire.cpp).
    static constexpr float                kFlameGlowLeastPixels = 6.0f;
    static constexpr float                kGlowLateSpread = 3.0f;     // how much wider a glow given after the finish is laid on the screen
    std::vector<GlowConstants>            glows_placed_;              // render thread: the glows of a step, as they fall on the screen
    Image                                 glow_image_;                // the frame's glows, at bloom's first level's size, for Bloom to add
    bool                                  glows_drawn_ = false;       // while playing: glows were drawn into glow_image_ this frame
    std::vector<HeatPlaced>               heat_placed_;               // render thread: the heat sources of a step, as they fall on the screen
    Fog                                   scene_fog_;                 // while playing: the fog of the last fogged mesh on the screen, which the shadows fade by
    Mat4                                  scene_projection_{};        // while playing: that mesh's eye to clip
    std::array<float, 4>                  scene_unproject_w_{};       // while playing: the last row of its inverse, from (ndc, depth, 1) to 1 / w
    std::array<float, 4>                  fog_unproject_w_{};         // while playing: the same, of the mesh scene_fog_ came from
    std::unordered_set<TextureId>         linear_held_;               // render thread: surfaces holding linear light, drawn or copied into before a finish
    bool                                  interface_clear_ = true;    // while playing: it's to be cleared the next time it's drawn into
    bool                                  interface_depth_ready_ = false; // while playing: the interface's depth has been copied from the scene's this frame
    bool                                  screen_on_interface_depth_ = false; // while playing: drawing on the screen against the interface's depth
    bool                                  scene_depth_touched_ = false;   // while playing: something may have changed the scene's depth or stencil since the frame's clear
    bool                                  rendering_scene_depth_ = false; // the rendering under way has the scene's depth attached
    bool                                  rendering_depth_ = true;        // and has depth attached at all
    VkImage                               interface_depth_image_ = VK_NULL_HANDLE; // the interface's own 3D tests against this, not the scene's depth
    VmaAllocation                         interface_depth_allocation_ = VK_NULL_HANDLE;
    VkImageView                           interface_depth_view_ = VK_NULL_HANDLE;
    Camera                                camera_;
    struct PlacedLight {
        PointLight light;
        float      eye[3] = {};
        float      nearness = 0.0f; // how near the camera its reach comes
    };
    std::vector<PlacedLight>              placed_lights_; // PrepareLights's, kept for its memory
    struct PlacedContact {
        ContactShadow shadow;
        float         eye[3] = {};
        float         nearness = 0.0f; // how near the camera its reach comes
    };
    std::vector<PlacedContact>            placed_contacts_; // PlaceContacts's, kept for its memory
    std::vector<std::uint8_t>             mesh_character_;  // this frame: each mesh record drawn in the characters' pass, which contact shadows leave alone
    bool                                  shadows_on_ = false; // this frame's sun casts shadows (PlaceCascades), into these cascades
    std::array<Mat4, kMostCascades>       cascade_clips_{};
    std::array<float, kMostCascades>      cascade_texels_{};
    // The cascades a tick's first playing drew, kept for its other frames: the far ones aren't drawn again until the next tick (RenderShadows).
    struct FarCascades {
        std::uint64_t                   serial = 0; // the tick, or none
        Vec3                            direction;
        float                           distance = 0.0f;
        std::array<Mat4, kMostCascades> clips{};
        std::array<float, kMostCascades> texels{};
    };
    FarCascades                           far_cascades_;
    bool                                  lean_ = false;           // this frame is a tick's first playing that leaves the screen alone (PlaysLean)
    bool                                  newest_lean_ = false;    // the newest tick's first playing was so
    bool                                  lean_reads_last_ = false; // this lean first playing's tick reads the last picture: its frames shown keep theirs
    bool                                  newest_reads_last_ = false; // the newest tick, played lean, so
    bool                                  shown_kept_picture_ = false; // a frame shown of the newest tick, played lean, kept its picture as the last
    std::uint64_t                         picture_swapped_for_ = 0; // the lean tick whose first playing swapped the last picture away
    std::uint64_t                         depth_owed_ = 0;         // the newest tick, played lean, whose depth reads no frame shown has answered yet
    std::uint64_t                         playing_serial_ = 0;     // the tick being played
    const Tick                           *playing_tick_ = nullptr; // and the tick itself, while it is
    std::vector<Tick::DrawFires>          fires_waiting_;          // flames drawn while the screen held the game's encoding, waiting for it to hold light
    std::vector<TextureId>                promotions_;
    std::vector<std::uint8_t>             taints_;                 // by command, of the newest tick played lean: what's the screen's (PlaysLean)             // copies of the screen the next first playing takes from the last frame shown
    bool                                  screen_only_ = false;    // this frame plays only the screen of a tick played lean, which a later tick reads
    bool                                  last_drawn_lean_ = false; // the last frame drawn was a lean first playing: the screen holds no picture
    bool                                  frame_open_ = false;     // the lean playing's frame, not yet sent: the next playing goes on in it
    std::vector<TextureId>                skipped_;                // what the newest tick, played lean, left to the frames shown: its copies of the screen, the surfaces drawn from them, its picture; sorted
    bool                                  keep_far_cascades_ = false; // this frame draws only the near cascade
    struct PlacedImmediate {
        bool         placed = false;
        VkDeviceSize vertex_offset = 0;
        VkDeviceSize index_offset = 0;
    };
    std::vector<PlacedImmediate>          placed_immediates_;  // meshes made anew each tick, placed for the sun's shadow and drawn from there
    std::vector<std::uint8_t>             early_;              // the commands played before the sun's shadows (PoseCastersEarly)
    std::vector<std::uint8_t>             prepassed_;          // the meshes whose depth foliage's pre-pass laid this frame (Run)
    std::vector<std::uint32_t>            prepass_run_;        // a run of foliage whose depth is laid when its first is drawn
    Prepass                               prepass_ = Prepass::None; // how RecordMesh draws the mesh in hand
    mutable std::vector<Mat4>             object_worlds_;      // each object's own world (FillObject, each worker its own), for the cascades
    ShadowMap                             shadow_map_;         // made when the sun first casts
    ShadowMap                             shelter_map_;        // the wind's shelter (RenderShelter), made when first drawn
    // The near level's blades, a clump a 25 cm texel, out to 128 m from the camera (beyond where they're all there round the player, and their hand-over);
    // the far level's cards, at a metre, out to 250 m.
    std::array<GroundLevel, 3>            ground_ = {{{.size = 1024, .reach = 128.0f, .above = 50.0f, .below = 50.0f, .from = 0.0f, .to = 120.0f, .per_texel = 1.0f, .most_here = 12, .blades = true},
                                                      {.size = 512, .reach = 256.0f, .above = 150.0f, .below = 150.0f, .from = 0.0f, .to = 250.0f, .per_texel = 16.0f, .most_here = 4},
                                                      {.size = 1024, .reach = 128.0f, .above = 50.0f, .below = 50.0f, .from = 0.0f, .to = 120.0f, .per_texel = 1.0f, .most_here = 12, .blades = true, .beneath = 0}}};
    std::array<Image, 2>                  trail_;              // where the grass is pressed (RunTrail): this tick's and the tick before's
    std::uint32_t                         trail_now_ = 0;
    std::atomic<int>                      vegetation_distance_ = 1; // SetVegetationDistance
    std::array<float, 2>                  trail_place_ = {};   // the middle of this tick's, and the tick before's
    std::array<float, 2>                  trail_before_place_ = {};
    std::uint64_t                         trail_serial_ = 0;
    bool                                  trail_valid_ = false;
    bool                                  trail_before_valid_ = false;
    double                                sway_time_ = -1.0;        // the wind's time this frame draws swaying plants at, and the frame before's
    double                                sway_time_before_ = -1.0;
    double                                grass_time_before_ = -1.0; // the wind's time and strength the frame before drew the grass with
    float                                 grass_wind_before_ = 0.0f;
    std::uint32_t                         grass_most_counted_ = 0; // DC_GRASS_TRACE
    std::uint32_t                         grass_most_thin_ = 0;
    std::uint32_t                         grass_frames_counted_ = 0;
    MeshId                                grass_mesh_ = MeshId::None; // the blades (MakeGrassMesh), filled each frame by grass.comp
    TextureId                             grass_picture_ = TextureId::None; // their clumps' picture (GrassPicture)
    TextureId                             gust_field_ = TextureId::None;    // the wind's gusts (GustField)
    mutable std::vector<std::uint8_t>     gust_pixels_;                     // the game's thread: the field, for Gust and the texture
    std::uint64_t                         wind_ticks_ = 0;                  // the game's thread: ticks described, the gusts' clock
    bool                                  wind_held_ = false;               // the game's thread: the last tick's wind held its clock (paused)
    MeshId                                grass_blades_mesh_ = MeshId::None; // the thin blades round the player (MakeGrassMesh)
    Buffer                                grass_blades_draw_;
    VkBuffer                              pulled_records_ = VK_NULL_HANDLE; // RecordMesh's thin grass blades' records, for BindSurface
    Buffer                                grass_draw_;         // its indirect draw: as many blades as were made
    bool                                  grass_recorded_ = false; // the tick being described has its grass draw
    ShelterPlace                          shelter_drawn_;      // where it was last drawn
    std::uint64_t                         shelter_serial_ = 0; // the tick it was last drawn in, 0 for never
    std::uint64_t                         shelter_generation_ = 0; // counts drawings and forgettings (ForgetShelter)
    std::uint64_t                         shelter_forgotten_ = 0;  // the generation of the last forgetting
    std::uint64_t                         shelter_kept_ = 0;       // and of the map kept
    mutable std::mutex                    shelter_lock_;       // over the heights and the place known, below, which the GPU's answer replaces and any thread reads
    std::vector<float>                    shelter_heights_;    // the highest surface's height at each texel, rows along z; empty for none known
    ShelterPlace                          shelter_known_;
    ShadowMap                             shadow_stand_in_;    // a map that shadows nothing, bound when no sun casts
    bool                                  lights_on_ = false;  // this frame's point lights (PrepareLights): whether there are any, and the scene they light
    std::uint32_t                         light_view_ = 0;
    Mat4                                  light_projection_{};
    Mat4                                  light_inverse_{};    // and that projection's inverse
    bool                                  occluding_ = false;  // this frame draws ambient occlusion (RenderOcclusion), from this camera:
    std::uint32_t                         occlusion_view_ = 0;
    Mat4                                  occlusion_projection_{};
    Mat4                                  occlusion_inverse_{};
    bool                                  occlusion_on_ = false; // and has drawn it, for the screen's lit meshes
    Image                                 occlusion_depth_;    // ambient occlusion's depth first, half the screen's size, made when first wanted
    Image                                 occlusion_raw_;      // its occlusion, and that blurred (occlusion_): the share of the ambient reaching, and eye distance
    Image                                 occlusion_;
    Image                                 occlusion_mask_;     // with its depth first: 1 where a character was drawn, so it isn't darkened by itself
    SceneLight                            scene_light_;               // SetSceneLight's, recorded with each mesh draw
    std::map<MeshId, Mesh>                meshes_;
    std::uint32_t                         next_mesh_ = 0;
    std::map<TextureId, Image>            textures_;
    std::map<VkImage, Image>              mips_stale_; // textures whose first level changed since their chain was made (MakeMips)
    std::uint32_t                         next_texture_ = 0;
    TextureId                             white_ = TextureId::None;
    TextureId                             flat_ = TextureId::None;
    const Image                          *detail_image_ = nullptr; // while playing: the normal map of the mesh being drawn
    const Image                          *occlusion_image_ = nullptr; // and its occlusion map
    const Image                          *path_image_ = nullptr;      // and a path's map (MeshDraw::path_map)
};

} // namespace

std::unique_ptr<Renderer> CreateVulkanRenderer(const VulkanHost &host) {
    if (!(host.frame_width > 0.0f) || !(host.frame_height > 0.0f)) {
        throw std::invalid_argument("the host gave no frame size");
    }
    return std::make_unique<VulkanRenderer>(host);
}

void SetInterpolation(Renderer &renderer, bool interpolate) {
    static_cast<VulkanRenderer &>(renderer).SetInterpolation(interpolate);
}

std::uint64_t FramesShown(const Renderer &renderer) {
    return static_cast<const VulkanRenderer &>(renderer).FramesShown();
}

std::vector<ClassTally> TakeClassTally(Renderer &renderer) {
    return static_cast<VulkanRenderer &>(renderer).TakeClassTally();
}

std::vector<PassStretch> TickPasses(Renderer &renderer) {
    return static_cast<VulkanRenderer &>(renderer).TickPasses();
}

std::vector<StepReport> TickSteps(Renderer &renderer) {
    return static_cast<VulkanRenderer &>(renderer).TickSteps();
}

PaceReport TakePace(Renderer &renderer) {
    return static_cast<VulkanRenderer &>(renderer).TakePace();
}

std::vector<std::uint8_t> ReadMoment(Renderer &renderer, float moment, std::uint32_t *width, std::uint32_t *height) {
    return static_cast<VulkanRenderer &>(renderer).Read(width, height, moment);
}

std::vector<std::uint8_t> ReadScreen(Renderer &renderer, std::uint32_t *width, std::uint32_t *height) {
    return static_cast<VulkanRenderer &>(renderer).Read(width, height);
}

MotionPicture ReadMotion(Renderer &renderer) {
    return static_cast<VulkanRenderer &>(renderer).ReadMotionPicture();
}

std::vector<std::uint8_t> ReadOutput(Renderer &renderer, DisplayOutput output, std::uint32_t *width, std::uint32_t *height) {
    return static_cast<VulkanRenderer &>(renderer).Read(width, height, std::nullopt, output);
}

void SetPresentMode(Renderer &renderer, PresentMode mode) {
    static_cast<VulkanRenderer &>(renderer).SetPresentMode(mode);
}

void SetDisplayOutput(Renderer &renderer, DisplayOutput output) {
    static_cast<VulkanRenderer &>(renderer).SetDisplayOutput(output);
}

void SetHdrBrightness(Renderer &renderer, float paper_white, float peak_brightness) {
    static_cast<VulkanRenderer &>(renderer).SetHdrBrightness(paper_white, peak_brightness);
}

void SetHdrPatches(Renderer &renderer, std::span<const HdrPatch> patches) {
    static_cast<VulkanRenderer &>(renderer).SetHdrPatches(patches);
}

void SetFrameLimit(Renderer &renderer, double frames_per_second) {
    static_cast<VulkanRenderer &>(renderer).SetFrameLimit(frames_per_second);
}

MemoryRoom RoomFor(const Renderer &renderer) {
    return static_cast<const VulkanRenderer &>(renderer).Room();
}

void SetRenderScale(Renderer &renderer, float scale) {
    static_cast<VulkanRenderer &>(renderer).SetRenderScale(scale);
}

void SetAntiAliasing(Renderer &renderer, AntiAliasing mode) {
    static_cast<VulkanRenderer &>(renderer).SetAntiAliasing(mode);
}

bool FsrAvailable(Renderer &renderer) {
    return static_cast<VulkanRenderer &>(renderer).FsrAvailable();
}

void SetPlanarReflections(Renderer &renderer, bool planar) {
    static_cast<VulkanRenderer &>(renderer).SetPlanarReflections(planar);
}

void SetShadowMapSize(Renderer &renderer, std::uint32_t size) {
    static_cast<VulkanRenderer &>(renderer).SetShadowMapSize(size);
}

void SetVegetationDistance(Renderer &renderer, int distance) {
    static_cast<VulkanRenderer &>(renderer).SetVegetationDistance(distance);
}

void SetAmbientOcclusion(Renderer &renderer, bool on) {
    static_cast<VulkanRenderer &>(renderer).SetAmbientOcclusion(on);
}

void SetBloom(Renderer &renderer, float bloom) {
    static_cast<VulkanRenderer &>(renderer).SetBloom(bloom);
}

void SetWaterClarity(Renderer &renderer, float clarity) {
    static_cast<VulkanRenderer &>(renderer).SetWaterClarity(clarity);
}

void SetPointLights(Renderer &renderer, std::uint32_t lights) {
    static_cast<VulkanRenderer &>(renderer).SetPointLights(lights);
}

void SetAnisotropy(Renderer &renderer, int samples) {
    static_cast<VulkanRenderer &>(renderer).SetAnisotropy(samples);
}

void SetTickRate(Renderer &renderer, double ticks_per_second) {
    static_cast<VulkanRenderer &>(renderer).SetTickRate(ticks_per_second);
}

DisplayOutput ShownOutput(Renderer &renderer) {
    return static_cast<VulkanRenderer &>(renderer).ShownOutput();
}

std::string DescribeWindow(Renderer &renderer) {
    return static_cast<VulkanRenderer &>(renderer).WindowDescription();
}

std::string RendererDeviceName(const Renderer &renderer) {
    return static_cast<const VulkanRenderer &>(renderer).DeviceName();
}

GpuFacts RendererGpu(const Renderer &renderer) {
    return static_cast<const VulkanRenderer &>(renderer).Facts();
}

} // namespace noktus
