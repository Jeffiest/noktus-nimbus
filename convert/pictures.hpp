#pragma once

// The game's pictures, decoded to what the data's texture documents hold: TIM2 files, and the banks of them (IMG, IM2, IM3).
//
// A TIM2 file is a 16-byte header ("TIM2", its version, an alignment flag at byte 5 that puts the first picture at 0x80 instead of 16, then
// the picture count at byte 6), then each picture: its own header (its total, palette, texel and header sizes, its mipmap count at 17, its
// palette's kind at 18, its texels' kind at 19, width and height at 20 and 22), its texels level by level, then its palette. Texels are
// 16-, 24- or 32-bit colour (kinds 1 to 3) or 4- or 8-bit palette indices (kinds 4 and 5).
//
// A bank starts "IMG", "IM2" or "IM3" and lists its pictures by name; IM3's entries also say which group (block) a picture loads into, whether
// its texels are in the GS's order, whether it has texels at all, how it wraps, and its size. An entry whose name starts '#' is a script, which
// animates pictures by copying one's palette into another.
//
// What's accepted, and the names given, are the data's since Kazarov's texture converter made its first documents: the game and datapacks
// name what that made, so a picture this reads differently would be a different texture.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "bytes.hpp"

namespace noktus::convert {

using View = std::span<const unsigned char>;

/** One TIM2 picture. */
struct Image {
    struct Level {
        int   width = 0;
        int   height = 0;
        Bytes texels;          /**< RGBA rows, top first; or one palette index a texel, if indexed. */
        bool  indexed = false;
    };
    int                width = 0;
    int                height = 0;
    int                source_bpp = 0; /**< 16, 24, 32, 4 or 8. */
    std::vector<Level> levels;         /**< Up to four mipmaps; none for a picture kept without texels. */
    Bytes              palette;        /**< 256 RGBA colours, for indexed texels; empty otherwise. */
    std::size_t        size = 0;       /**< What it takes in its file, to the next picture. */
};

/**
 * The pictures of a TIM2 file. `swizzled`: its 8-bit texels are in the GS's block order (an IM2 bank's are). `no_image`: its header alone,
 * with no texels or palette read. Without `colour`, only indexed texels are read, as when only names are planned. A Failure if it isn't one.
 */
std::vector<Image> ReadTim2(View file, bool swizzled, bool no_image, bool colour = true);
/** How many bytes the TIM2 file at the start of `bytes` takes; a Failure if none starts there. */
std::size_t Tim2Extent(View bytes);

struct BankEntry {
    std::string   name;     /**< As the documents spell it: see Encoded. */
    std::size_t   offset = 0;
    bool          swizzled = false;
    std::int32_t  block = 0;
    bool          no_image = false;
    std::uint64_t clamp = 0; /**< The GS's CLAMP register: how the picture wraps. */
    std::size_t   size = 0;  /**< IM3's own; 0 in IMG and IM2, whose pictures are as long as their TIM2 says. */
};

struct Bank {
    std::string            kind; /**< "img", "im2" or "img3" (an IM3), as the documents name it. */
    std::vector<BankEntry> entries;
};

/** A bank's entries; a Failure if it isn't one. */
Bank ReadBank(View file);
/** How many bytes the bank at the start of `bytes` takes, to its last picture's end; a Failure if none starts there. */
std::size_t BankExtent(View bytes);

/**
 * A few of the dungeons' item pictures are an IMG header whose count isn't one, naming the picture, with one whole TIM2 file somewhere
 * after byte 64. That picture and its name, or none if this isn't such a file; a Failure if it's ambiguous.
 */
std::optional<std::pair<std::string, std::vector<Image>>> ReadWrappedPicture(View file);

/** A level's colours: its own, or its indices looked up in `palette`. */
Bytes Colours(const Image::Level &level, View palette);

/** A name from the game's files as the documents spell it: bytes past ASCII and '%' written %XX, backslashes as slashes. */
std::string Encoded(View bytes);

} // namespace noktus::convert
