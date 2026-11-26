#pragma once

// Little pieces the converter's stages share: reading and writing whole files, little-endian words, and its one kind of failure.

#include <cstdint>
#include <filesystem>
#include <format>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace noktus::convert {

using Bytes = std::vector<unsigned char>;

/** Why a conversion stopped, in words for the player. */
struct Failure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

template <class... Args>
[[noreturn]] void Fail(std::format_string<Args...> format, Args &&...args) {
    throw Failure(std::format(format, std::forward<Args>(args)...));
}

inline std::uint32_t Word(std::span<const unsigned char> bytes, std::size_t at) {
    if (at + 4 > bytes.size()) {
        Fail("a word read past the end of {} bytes", bytes.size());
    }
    return bytes[at] | bytes[at + 1] << 8 | bytes[at + 2] << 16 | static_cast<std::uint32_t>(bytes[at + 3]) << 24;
}

inline std::uint16_t Half(std::span<const unsigned char> bytes, std::size_t at) {
    if (at + 2 > bytes.size()) {
        Fail("a half-word read past the end of {} bytes", bytes.size());
    }
    return static_cast<std::uint16_t>(bytes[at] | bytes[at + 1] << 8);
}

inline void PutWord(std::span<unsigned char> bytes, std::size_t at, std::uint32_t value) {
    for (int i = 0; i < 4; i++) {
        bytes[at + i] = static_cast<unsigned char>(value >> (8 * i));
    }
}

/** A path as UTF-8, for messages and documents. */
inline std::string Text(const std::filesystem::path &path) {
    const std::u8string text = path.generic_u8string();
    return std::string(reinterpret_cast<const char *>(text.data()), text.size());
}

/** FNV-1a, 64-bit: how a disc's index is told from another's. */
inline std::uint64_t Fnv1a(std::span<const unsigned char> bytes) {
    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (const unsigned char byte : bytes) {
        hash = (hash ^ byte) * 0x100000001b3ull;
    }
    return hash;
}

Bytes ReadWhole(const std::filesystem::path &path);
void  WriteWhole(const std::filesystem::path &path, std::span<const unsigned char> bytes);
bool  SameSize(const std::filesystem::path &path, std::uint64_t size);

} // namespace noktus::convert
