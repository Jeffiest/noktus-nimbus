#include "pictures.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>

#include "containers.hpp"

namespace noktus::convert {

namespace {

View Within(View bytes, std::size_t at, std::size_t size) {
    if (at > bytes.size() || size > bytes.size() - at) {
        Fail("{} bytes at {} lie past the end of {}", size, at, bytes.size());
    }
    return bytes.subspan(at, size);
}

std::uint64_t Long(View bytes, std::size_t at) {
    return Word(bytes, at) | std::uint64_t(Word(bytes, at + 4)) << 32;
}

bool Starts(View bytes, std::string_view magic) {
    return bytes.size() >= magic.size() && std::memcmp(bytes.data(), magic.data(), magic.size()) == 0;
}

// The GS counts alpha to 0x80 for opaque; doubled, and 0x80 and over opaque.
unsigned char Alpha(unsigned char alpha) {
    return static_cast<unsigned char>(std::min(alpha * 2, 255));
}

// A 16-bit colour, five bits each of red, green and blue: opaque if its top bit is set or it isn't black, as the GS's TEXA leaves it.
void PutColour16(Bytes &out, std::uint16_t value) {
    const auto r = static_cast<unsigned char>((value & 31) << 3);
    const auto g = static_cast<unsigned char>(((value >> 5) & 31) << 3);
    const auto b = static_cast<unsigned char>(((value >> 10) & 31) << 3);
    out.insert(out.end(), {r, g, b, static_cast<unsigned char>((value & 0x8000) != 0 || (r | g | b) != 0 ? 255 : 0)});
}

std::size_t TexelBytes(std::size_t width, std::size_t height, int kind) {
    const std::size_t count = width * height;
    switch (kind) {
        case 1: return count * 2;
        case 2: return count * 3;
        case 3: return count * 4;
        case 4: return (count + 1) / 2;
        case 5: return count;
        default: Fail("a TIM2 picture of an unknown kind, {}", kind);
    }
}

Image::Level ReadLevel(View raw, int width, int height, int kind, bool swizzled) {
    Image::Level level{.width = width, .height = height, .texels = {}, .indexed = kind >= 4};
    const std::size_t count = std::size_t(width) * height;
    Bytes            &out = level.texels;
    out.reserve(level.indexed ? count : count * 4);
    switch (kind) {
        case 1:
            for (std::size_t i = 0; i < count; i++) {
                PutColour16(out, Half(raw, i * 2));
            }
            break;
        case 2:
            for (std::size_t i = 0; i < count; i++) {
                out.insert(out.end(), {raw[i * 3], raw[i * 3 + 1], raw[i * 3 + 2], 255});
            }
            break;
        case 3:
            for (std::size_t i = 0; i < count; i++) {
                out.insert(out.end(), {raw[i * 4], raw[i * 4 + 1], raw[i * 4 + 2], Alpha(raw[i * 4 + 3])});
            }
            break;
        case 4:
            for (std::size_t i = 0; i < count; i++) {
                out.push_back(static_cast<unsigned char>((raw[i / 2] >> ((i & 1) * 4)) & 15)); // the low nibble first
            }
            break;
        default:
            // Only whole 16-by-16 blocks were ever stored in the GS's order.
            if (swizzled && width % 16 == 0 && height % 16 == 0) {
                for (int y = 0; y < height; y++) {
                    for (int x = 0; x < width; x++) {
                        out.push_back(raw[TexelAt(x, y, width)]);
                    }
                }
            } else {
                out.assign(raw.begin(), raw.begin() + static_cast<std::ptrdiff_t>(count));
            }
            break;
    }
    return level;
}

// 16 or 256 colours, as 256 RGBA. A palette of 32-bit colours for 8-bit texels is kept in the GS's order (bits 3 and 4 of its index
// swapped) unless its kind says otherwise.
Bytes ReadPalette(View raw, int kind, int palette_kind) {
    const std::size_t count = kind == 4 ? 16 : 256;
    const bool        short_colours = (palette_kind & 0x3F) == 1;
    Within(raw, 0, count * (short_colours ? 2 : 4));
    Bytes palette(256 * 4, 0);
    Bytes colour;
    for (std::size_t i = 0; i < count; i++) {
        colour.clear();
        if (short_colours) {
            PutColour16(colour, Half(raw, i * 2));
        } else {
            colour = {raw[i * 4], raw[i * 4 + 1], raw[i * 4 + 2], Alpha(raw[i * 4 + 3])};
        }
        const std::size_t slot = kind == 5 && (palette_kind & 0xC0) == 0 ? static_cast<std::size_t>(PaletteSlot(static_cast<int>(i))) : i;
        std::ranges::copy(colour, palette.begin() + static_cast<std::ptrdiff_t>(slot * 4));
    }
    return palette;
}

Image ReadPicture(View file, std::size_t at, bool swizzled, bool no_image, bool colour) {
    const View        header = Within(file, at, 0x30);
    std::size_t       total = Word(header, 0);
    const std::size_t palette_bytes = Word(header, 4);
    const std::size_t texel_bytes = Word(header, 8);
    const std::size_t header_bytes = Half(header, 12);
    const int         mipmaps = header[17];
    const int         palette_kind = header[18];
    const int         kind = header[19];
    const int         width = Half(header, 20);
    const int         height = Half(header, 22);
    if (width == 0 || height == 0 || kind < 1 || kind > 5 || mipmaps > 16) {
        Fail("a TIM2 picture of no size or an unknown kind");
    }
    const std::size_t least = header_bytes + (no_image ? 0 : texel_bytes + palette_bytes);
    // With mipmaps, the header goes on to say how long each level is.
    const std::size_t least_header = mipmaps > 1 ? 0x40 + 4 * std::size_t(std::min(mipmaps, 4)) : 0x30;
    if (header_bytes < least_header || at + least > file.size()) {
        Fail("a TIM2 picture's sizes don't fit");
    }
    if (total < least || at + total > file.size()) {
        total = least; // the game's own totals aren't always to be trusted
    }
    Image image{.width = width, .height = height, .source_bpp = std::array{0, 16, 24, 32, 4, 8}[kind], .levels = {}, .palette = {}, .size = total};
    if (no_image) {
        return image;
    }
    std::size_t       position = at + header_bytes;
    const std::size_t texels_end = at + header_bytes + texel_bytes;
    for (int i = 0; i < std::clamp(mipmaps, 1, 4); i++) {
        const int         level_width = std::max(width >> i, 1);
        const int         level_height = std::max(height >> i, 1);
        const std::size_t needed = TexelBytes(level_width, level_height, kind);
        if (position + needed > texels_end) {
            Fail("a TIM2 picture's mipmap lies past its texels");
        }
        const View raw = Within(file, position, needed);
        if (colour || kind >= 4) {
            image.levels.push_back(ReadLevel(raw, level_width, level_height, kind, swizzled));
        } else {
            image.levels.push_back({.width = level_width, .height = level_height, .texels = {}, .indexed = false});
        }
        position += mipmaps > 1 ? Word(file, at + 0x40 + 4 * std::size_t(i)) : needed;
    }
    if (kind >= 4) {
        if (palette_bytes == 0) {
            Fail("an indexed TIM2 picture has no palette");
        }
        image.palette = ReadPalette(Within(file, texels_end, palette_bytes), kind, palette_kind);
    }
    return image;
}

std::size_t FirstPicture(View file) {
    return file[5] != 0 ? 0x80 : 16;
}

} // namespace

std::vector<Image> ReadTim2(View file, bool swizzled, bool no_image, bool colour) {
    const View header = Within(file, 0, 16);
    if (!Starts(header, "TIM2") || header[5] > 1) {
        Fail("not a TIM2 file");
    }
    const std::size_t count = Half(header, 6);
    if (count == 0 || count > 256) {
        Fail("a TIM2 file of {} pictures", count);
    }
    std::vector<Image> images;
    images.reserve(count);
    for (std::size_t at = FirstPicture(file); images.size() < count;) {
        images.push_back(ReadPicture(file, at, swizzled, no_image, colour));
        at += images.back().size;
    }
    return images;
}

std::size_t Tim2Extent(View bytes) {
    const std::vector<Image> images = ReadTim2(bytes, false, false, false);
    const std::size_t        first = FirstPicture(bytes);
    if (images.size() == 1) {
        // A lone picture ends where its header, texels and palette do, whatever its total says.
        const View header = Within(bytes, first, 0x30);
        return first + Half(header, 12) + Word(header, 8) + Word(header, 4);
    }
    std::size_t end = first;
    for (const Image &image : images) {
        end += image.size;
    }
    return end;
}

Bank ReadBank(View file) {
    const View header = Within(file, 0, 16);
    Bank       bank;
    if (Starts(header, std::string_view("IMG\0", 4))) {
        bank.kind = "img";
    } else if (Starts(header, std::string_view("IM2\0", 4))) {
        bank.kind = "im2";
    } else if (Starts(header, std::string_view("IM3\0", 4))) {
        bank.kind = "img3";
    } else {
        Fail("not a picture bank");
    }
    const bool        im3 = bank.kind == "img3";
    const std::size_t count = Word(header, im3 ? 8 : 4);
    const std::size_t stride = im3 ? 64 : 48;
    if (count > 16384 || 16 + count * stride > file.size()) {
        Fail("a picture bank of {} entries", count);
    }
    bank.entries.reserve(count);
    for (std::size_t i = 0; i < count; i++) {
        const View        entry = Within(file, 16 + i * stride, stride);
        const std::size_t name_end = static_cast<std::size_t>(std::find(entry.data(), entry.data() + 32, 0) - entry.data());
        BankEntry         read{.name = Encoded(entry.first(name_end)), .offset = Word(entry, im3 ? 36 : 32)};
        if (read.offset >= file.size()) {
            Fail("a picture bank's entry {} lies past its end", i);
        }
        if (im3) {
            read.swizzled = Word(entry, 40) != 0;
            read.block = std::max(static_cast<std::int32_t>(Word(entry, 44)), 0);
            read.no_image = Half(entry, 48) != 0;
            read.size = Word(entry, 52);
            read.clamp = Long(entry, 56);
        } else {
            read.swizzled = bank.kind == "im2";
        }
        bank.entries.push_back(std::move(read));
    }
    return bank;
}

std::size_t BankExtent(View bytes) {
    const Bank  bank = ReadBank(bytes);
    std::size_t end = 16 + bank.entries.size() * (bank.kind == "img3" ? 64 : 48);
    for (const BankEntry &entry : bank.entries) {
        const bool        picture = !entry.name.starts_with('#');
        const std::size_t size = entry.size == 0 && picture ? Tim2Extent(bytes.subspan(entry.offset)) : entry.size;
        end = std::max(end, entry.offset + size);
    }
    Within(bytes, 0, end);
    return end;
}

std::optional<std::pair<std::string, std::vector<Image>>> ReadWrappedPicture(View file) {
    if (file.size() < 64 || !Starts(file, std::string_view("IMG\0", 4))) {
        return std::nullopt;
    }
    const View        name = file.subspan(16, 32);
    const std::size_t name_end = static_cast<std::size_t>(std::find(name.data(), name.data() + name.size(), 0) - name.data());
    if (name_end == name.size() || name_end == 0) {
        return std::nullopt;
    }
    // The one place after the header where a TIM2 file starts that runs exactly to the end.
    std::optional<std::size_t> found;
    for (std::size_t at = 64; at + 4 <= file.size(); at++) {
        if (std::memcmp(file.data() + at, "TIM2", 4) != 0) {
            continue;
        }
        bool whole = false;
        try {
            whole = Tim2Extent(file.subspan(at)) == file.size() - at;
        } catch (const Failure &) {
        }
        if (whole) {
            if (found) {
                Fail("a wrapped item picture holds more than one whole TIM2 file");
            }
            found = at;
        }
    }
    if (!found) {
        return std::nullopt;
    }
    std::vector<Image> images = ReadTim2(file.subspan(*found), false, false);
    if (images.size() != 1) {
        Fail("a wrapped item picture's TIM2 file holds {} pictures", images.size());
    }
    return std::pair{Encoded(name.first(name_end)), std::move(images)};
}

Bytes Colours(const Image::Level &level, View palette) {
    if (!level.indexed) {
        return level.texels;
    }
    Bytes rgba;
    rgba.reserve(level.texels.size() * 4);
    for (const unsigned char index : level.texels) {
        const auto colour = palette.subspan(std::size_t(index) * 4, 4);
        rgba.insert(rgba.end(), colour.begin(), colour.end());
    }
    return rgba;
}

std::string Encoded(View bytes) {
    std::string text;
    for (const unsigned char byte : bytes) {
        if (byte >= 128 || byte == '%') {
            text += std::format("%{:02X}", unsigned{byte});
        } else {
            text += byte == '\\' ? '/' : static_cast<char>(byte);
        }
    }
    return text;
}

} // namespace noktus::convert
