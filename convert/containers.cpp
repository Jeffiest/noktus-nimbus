#include "containers.hpp"

#include <cstring>

#include "index.hpp"

namespace noktus::convert {

namespace {

constexpr std::size_t kEntryName = 64;
constexpr std::size_t kEntryWords = 12;                    // start, size, next
constexpr std::size_t kEntryBytes = kEntryName + kEntryWords; // what a reader needs before the member
constexpr std::size_t kWrittenEntry = 80;                  // the game's own packs pad the entry to 16 bytes
constexpr std::size_t kBankHeader = 16;
constexpr std::size_t kBankEntry = 48;
constexpr std::size_t kBankName = 32;
constexpr std::size_t kFileHeader = 16; // TIM2's, before the picture's own header

std::size_t Align16(std::size_t size) {
    return (size + 15) & ~std::size_t{15};
}

} // namespace

std::vector<Member> ReadPack(std::span<const unsigned char> pack) {
    std::vector<Member> members;
    for (std::size_t entry = 0; entry + kEntryBytes <= pack.size() && pack[entry] != 0;) {
        const void *name_end = std::memchr(pack.data() + entry, 0, kEntryName);
        if (name_end == nullptr) {
            Fail("a pack's entry at {} has a name with no end", entry);
        }
        const std::size_t start = Word(pack, entry + kEntryName);
        const std::size_t size = Word(pack, entry + kEntryName + 4);
        const std::size_t next = Word(pack, entry + kEntryName + 8);
        const std::size_t room = pack.size() - entry;
        if (start < kEntryBytes || start > room || size > room - start || next < kEntryBytes || next > room) {
            Fail("a pack's entry at {} points outside the pack", entry);
        }
        members.push_back({std::string(reinterpret_cast<const char *>(pack.data() + entry), static_cast<const char *>(name_end)),
                           Bytes(pack.begin() + static_cast<std::ptrdiff_t>(entry + start), pack.begin() + static_cast<std::ptrdiff_t>(entry + start + size))});
        entry += next;
    }
    return members;
}

Bytes WritePack(const std::vector<Member> &members) {
    Bytes pack;
    for (const Member &member : members) {
        if (member.name.size() >= kEntryName) {
            Fail("a pack member's name is too long: {}", member.name);
        }
        const std::size_t entry = pack.size();
        pack.resize(entry + kWrittenEntry);
        std::memcpy(pack.data() + entry, member.name.data(), member.name.size());
        PutWord(pack, entry + kEntryName, kWrittenEntry);
        PutWord(pack, entry + kEntryName + 4, static_cast<std::uint32_t>(member.bytes.size()));
        pack.insert(pack.end(), member.bytes.begin(), member.bytes.end());
        pack.resize(Align16(pack.size()));
        PutWord(pack, entry + kEntryName + 8, static_cast<std::uint32_t>(pack.size() - entry));
    }
    pack.resize(pack.size() + kEntryBytes); // the empty entry that ends it
    return pack;
}

bool AddCopy(std::vector<Member> &members, std::string_view name, std::string_view source) {
    const Member *original = nullptr;
    for (const Member &member : members) {
        if (SameFolded(member.name, name)) {
            return false;
        }
        if (original == nullptr && SameFolded(member.name, source)) {
            original = &member;
        }
    }
    if (original == nullptr) {
        return false;
    }
    Bytes copy = original->bytes; // before the push, which may move what it points at
    members.push_back({std::string(name), std::move(copy)});
    return true;
}

Picture FindPicture(std::span<const unsigned char> bank, std::string_view name) {
    if (bank.size() < kBankHeader || std::memcmp(bank.data(), "IM2", 3) != 0) {
        return {};
    }
    const std::uint32_t count = Word(bank, 4);
    if (kBankHeader + std::uint64_t(count) * kBankEntry > bank.size()) {
        return {};
    }
    for (std::uint32_t i = 0; i < count; i++) {
        const std::size_t entry = kBankHeader + i * kBankEntry;
        const char       *text = reinterpret_cast<const char *>(bank.data() + entry);
        if (std::string_view(text, strnlen(text, kBankName)) != name) {
            continue;
        }
        const std::size_t offset = Word(bank, entry + kBankName);
        if (offset + 2 * kFileHeader > bank.size() || std::memcmp(bank.data() + offset, "TIM2", 4) != 0) {
            return {};
        }
        // The picture header's own total isn't to be trusted in the game's files; its header, texel and palette sizes are.
        const std::size_t header = offset + kFileHeader;
        const std::size_t size = kFileHeader + Half(bank, header + 12) + Word(bank, header + 8) + Word(bank, header + 4);
        if (size > bank.size() - offset) {
            return {};
        }
        return {offset, size};
    }
    return {};
}

Bytes WriteBank(const std::vector<std::pair<std::string, Bytes>> &pictures) {
    Bytes bank(kBankHeader + pictures.size() * kBankEntry, 0);
    std::memcpy(bank.data(), "IM2", 3);
    PutWord(bank, 4, static_cast<std::uint32_t>(pictures.size()));
    for (std::size_t i = 0; i < pictures.size(); i++) {
        const auto &[name, picture] = pictures[i];
        if (name.size() >= kBankName) {
            Fail("a picture's name is too long: {}", name);
        }
        const std::size_t entry = kBankHeader + i * kBankEntry;
        std::memcpy(bank.data() + entry, name.data(), name.size());
        PutWord(bank, entry + kBankName, static_cast<std::uint32_t>(bank.size()));
        bank.insert(bank.end(), picture.begin(), picture.end());
    }
    return bank;
}

std::vector<std::uint32_t> PaletteColours(std::span<const unsigned char> picture) {
    const std::size_t header = kFileHeader;
    // Texels of 8 bits (kind 5) with a 256-colour palette.
    if (picture.size() < header + 32 || picture[header + 0x13] != 5 || Half(picture, header + 0x0E) != 256) {
        return {};
    }
    const std::size_t palette = header + Half(picture, header + 0x0C) + Word(picture, header + 8);
    if (palette + 256 * 4 > picture.size()) {
        return {};
    }
    std::vector<std::uint32_t> colours(256);
    for (int i = 0; i < 256; i++) {
        colours[i] = Word(picture, palette + i * 4) & 0xFFFFFF;
    }
    return colours;
}

std::size_t TexelAt(int x, int y, int width) {
    // 16 by 16 blocks, each in eight columns of two rows, the rows interleaved and offset by four every other pair.
    const std::size_t block = static_cast<std::size_t>((y & ~0xF) * width + (x & ~0xF) * 2);
    const std::size_t column = static_cast<std::size_t>(((((y & ~3) >> 1) + (y & 1)) & 7) * width * 2);
    const std::size_t across = static_cast<std::size_t>(((x + (((y + 2) >> 2) & 1) * 4) & 7) * 4);
    return block + column + across + static_cast<std::size_t>(((y >> 1) & 1) + ((x >> 2) & 2));
}

int PaletteSlot(int value) {
    return (value & ~0x18) | ((value & 0x08) << 1) | ((value & 0x10) >> 1);
}

} // namespace noktus::convert
