#pragma once

// SHA-256 (FIPS 180-4), for the names the data's texture documents have always had: a path too long for some file systems is named by its
// digest instead.

#include <array>
#include <span>
#include <string>
#include <string_view>

namespace noktus::convert {

std::array<unsigned char, 32> Sha256(std::span<const unsigned char> bytes);

/** The digest of `text`'s bytes in lower-case hex, 64 characters. */
std::string Sha256Hex(std::string_view text);

} // namespace noktus::convert
