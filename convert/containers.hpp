#pragma once

// The game's containers, as far as the data's fixes need them.
//
// A pack (.pak, .pac, .pim) is a run of entries: a 64-byte name, then three words (where the member's bytes start, from the entry; how
// many there are; where the next entry starts, from this one), ended by an entry whose name is empty. Members start 16-byte aligned.
//
// An IM2 bank holds named TIM2 pictures: "IM2", a picture count at byte 4, then from byte 16 a 48-byte entry for each (a 32-byte name, then
// where its picture starts in the bank).
//
// A TIM2 picture: a 16-byte file header, then the picture's own header, whose sizes say where its texels and its palette are.

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "bytes.hpp"

namespace noktus::convert {

struct Member {
    std::string name;
    Bytes       bytes;
};

/** A pack's members; a Failure if it isn't one. */
std::vector<Member> ReadPack(std::span<const unsigned char> pack);
/** A pack of these members, as the game's are laid out. */
Bytes WritePack(const std::vector<Member> &members);
/** Adds a copy of the member `source` as `name`, unless a member is already called that or `source` isn't there. */
bool AddCopy(std::vector<Member> &members, std::string_view name, std::string_view source);

/** Where a picture lies in a bank: its TIM2 file's start and length, or a length of 0 for none. */
struct Picture {
    std::size_t offset = 0;
    std::size_t size = 0;
};

Picture FindPicture(std::span<const unsigned char> bank, std::string_view name);
/** A bank of these named pictures, in order. */
Bytes WriteBank(const std::vector<std::pair<std::string, Bytes>> &pictures);

/** An 8-bit TIM2 picture's 256 palette colours as 0xBBGGRR, or none for any other kind. */
std::vector<std::uint32_t> PaletteColours(std::span<const unsigned char> picture);

/** Where an 8-bit picture's texel (x, y) is in its texels: the game's files keep them in the GS's 8-bit block order. */
std::size_t TexelAt(int x, int y, int width);
/** The palette entry a texel value names: the GS reads 8-bit palettes with bits 3 and 4 swapped, which this undoes (and does, both ways). */
int PaletteSlot(int value);

} // namespace noktus::convert
