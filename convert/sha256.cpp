#include "sha256.hpp"

#include <bit>
#include <cstdint>

namespace noktus::convert {

namespace {

constexpr std::array<std::uint32_t, 64> kRound = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
    0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
    0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
    0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
    0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
    0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

void Compress(std::array<std::uint32_t, 8> &state, const unsigned char *block) {
    std::array<std::uint32_t, 64> w{};
    for (int i = 0; i < 16; i++) {
        w[i] = std::uint32_t(block[4 * i]) << 24 | std::uint32_t(block[4 * i + 1]) << 16 | std::uint32_t(block[4 * i + 2]) << 8 | block[4 * i + 3];
    }
    for (int i = 16; i < 64; i++) {
        const std::uint32_t s0 = std::rotr(w[i - 15], 7) ^ std::rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const std::uint32_t s1 = std::rotr(w[i - 2], 17) ^ std::rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    auto [a, b, c, d, e, f, g, h] = state;
    for (int i = 0; i < 64; i++) {
        const std::uint32_t t1 = h + (std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25)) + ((e & f) ^ (~e & g)) + kRound[i] + w[i];
        const std::uint32_t t2 = (std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }
    const std::array<std::uint32_t, 8> add = {a, b, c, d, e, f, g, h};
    for (int i = 0; i < 8; i++) {
        state[i] += add[i];
    }
}

} // namespace

void Sha256Stream::Add(std::span<const unsigned char> bytes) {
    length_ += bytes.size();
    std::size_t at = 0;
    if (held_ > 0) {
        while (held_ < 64 && at < bytes.size()) {
            block_[held_++] = bytes[at++];
        }
        if (held_ < 64) {
            return;
        }
        Compress(state_, block_.data());
        held_ = 0;
    }
    for (; at + 64 <= bytes.size(); at += 64) {
        Compress(state_, bytes.data() + at);
    }
    for (; at < bytes.size(); at++) {
        block_[held_++] = bytes[at];
    }
}

std::array<unsigned char, 32> Sha256Stream::Finish() {
    // The rest, a one bit, zeros, then the length in bits: one block or two.
    std::array<unsigned char, 128> tail{};
    for (std::size_t i = 0; i < held_; i++) {
        tail[i] = block_[i];
    }
    tail[held_] = 0x80;
    const std::size_t   blocks = held_ + 1 + 8 <= 64 ? 1 : 2;
    const std::uint64_t bits = length_ * 8;
    for (int i = 0; i < 8; i++) {
        tail[blocks * 64 - 1 - i] = static_cast<unsigned char>(bits >> (8 * i));
    }
    for (std::size_t i = 0; i < blocks; i++) {
        Compress(state_, tail.data() + 64 * i);
    }
    std::array<unsigned char, 32> digest{};
    for (int i = 0; i < 8; i++) {
        for (int j = 0; j < 4; j++) {
            digest[4 * i + j] = static_cast<unsigned char>(state_[i] >> (24 - 8 * j));
        }
    }
    return digest;
}

std::array<unsigned char, 32> Sha256(std::span<const unsigned char> bytes) {
    Sha256Stream stream;
    stream.Add(bytes);
    return stream.Finish();
}

std::string HexOf(std::span<const unsigned char> digest) {
    constexpr std::string_view kHex = "0123456789abcdef";
    std::string                hex;
    for (const unsigned char byte : digest) {
        hex += kHex[byte >> 4];
        hex += kHex[byte & 15];
    }
    return hex;
}

std::string Sha256Hex(std::string_view text) {
    return HexOf(Sha256(std::span(reinterpret_cast<const unsigned char *>(text.data()), text.size())));
}

} // namespace noktus::convert
