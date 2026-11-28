#include "png.hpp"

#include <climits>

// stb_image_write, kept to this file: its functions are static here, and it writes through a callback rather than opening files itself.
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#include <stb/stb_image_write.h>

namespace noktus::convert {

Bytes Png(std::uint32_t width, std::uint32_t height, std::span<const unsigned char> rgba) {
    // stb works in int: a row's bytes and the whole picture's must fit one.
    if (width == 0 || height == 0 || width > INT_MAX / 4 || height > INT_MAX / (width * 4) || rgba.size() != std::size_t(width) * height * 4) {
        Fail("a PNG of {} by {} can't hold {} bytes of texels", width, height, rgba.size());
    }
    Bytes      out;
    const auto append = [](void *context, void *data, int size) {
        auto       *into = static_cast<Bytes *>(context);
        const auto *bytes = static_cast<const unsigned char *>(data);
        into->insert(into->end(), bytes, bytes + size);
    };
    if (stbi_write_png_to_func(append, &out, static_cast<int>(width), static_cast<int>(height), 4, rgba.data(), static_cast<int>(width * 4)) == 0) {
        Fail("couldn't write a PNG of {} by {}: out of memory", width, height);
    }
    return out;
}

} // namespace noktus::convert
