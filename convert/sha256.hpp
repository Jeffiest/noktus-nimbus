#pragma once

// SHA-256 (FIPS 180-4), for the names the data's texture documents have always had: a path too long for some file systems is named by its
// digest instead; and for the launcher's updates, each checked against the digest GitHub gives for it.

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace noktus::convert {

std::array<unsigned char, 32> Sha256(std::span<const unsigned char> bytes);

/** SHA-256 of bytes given a piece at a time, for files too large to hold whole. */
class Sha256Stream {
public:
    void                          Add(std::span<const unsigned char> bytes);
    std::array<unsigned char, 32> Finish(); // once: the stream is spent after it

private:
    std::array<std::uint32_t, 8>   state_ = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::array<unsigned char, 64>  block_{};
    std::size_t                    held_ = 0; // bytes waiting in block_
    std::uint64_t                  length_ = 0;
};

/** A digest in lower-case hex. */
std::string HexOf(std::span<const unsigned char> digest);

/** The digest of `text`'s bytes in lower-case hex, 64 characters. */
std::string Sha256Hex(std::string_view text);

} // namespace noktus::convert
