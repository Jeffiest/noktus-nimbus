// The Vulkan Memory Allocator's code, compiled once (third_party/vma).
#include <cstdio>

#define VMA_IMPLEMENTATION
#define VMA_STATIC_VULKAN_FUNCTIONS 1
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 0
// Memory still held when the allocator goes is told, not an abort: a renderer that failed partway through starting goes with some held, and its error is
// the one worth reading.
#define VMA_ASSERT_LEAK(expr)                                                       \
    do {                                                                            \
        if (!(expr)) {                                                              \
            std::fprintf(stderr, "noktus: GPU memory still held at shutdown\n"); \
        }                                                                           \
    } while (false)
#include "vk_mem_alloc.h"
