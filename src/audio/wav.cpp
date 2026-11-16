#include <array>
#include <cstring>

#include "noktus/audio.hpp"

namespace noktus::audio {

namespace {

constexpr std::uint16_t kExtensible = 0xFFFE;
constexpr std::uint32_t kHeaderBytes = 68; // RIFF, WAVE, a 40-byte extensible fmt chunk, the data chunk's header

// Which speakers the channels are (WAVEFORMATEXTENSIBLE's mask), in the order Channels gives them.
std::uint32_t SpeakerMask(Speakers speakers) {
    switch (speakers) {
    case Speakers::Mono:
        return 0x4; // centre
    case Speakers::Stereo:
        return 0x3;
    case Speakers::Surround51:
        return 0x3F; // front pair, centre, bass, back pair
    case Speakers::Surround71:
        return 0x63F; // and the side pair
    }
    return 0x3;
}

void Put(std::uint8_t *&at, std::uint32_t value, std::size_t bytes) {
    for (std::size_t i = 0; i < bytes; i++) {
        *at++ = static_cast<std::uint8_t>(value >> (8 * i));
    }
}

void PutHeader(std::FILE *file, int rate, Speakers speakers, std::uint64_t data_bytes) {
    const auto                           channels = static_cast<std::uint32_t>(Channels(speakers));
    const std::uint32_t                  data = data_bytes > 0xFFFFFFFFull - kHeaderBytes ? 0xFFFFFFFFu - kHeaderBytes : static_cast<std::uint32_t>(data_bytes);
    std::array<std::uint8_t, kHeaderBytes> header{};
    std::uint8_t                         *at = header.data();
    std::memcpy(at, "RIFF", 4), at += 4;
    Put(at, kHeaderBytes - 8 + data, 4);
    std::memcpy(at, "WAVEfmt ", 8), at += 8;
    Put(at, 40, 4);
    Put(at, kExtensible, 2);
    Put(at, channels, 2);
    Put(at, static_cast<std::uint32_t>(rate), 4);
    Put(at, static_cast<std::uint32_t>(rate) * channels * 4, 4);
    Put(at, channels * 4, 2);
    Put(at, 32, 2);
    Put(at, 22, 2);
    Put(at, 32, 2);
    Put(at, SpeakerMask(speakers), 4);
    // KSDATAFORMAT_SUBTYPE_IEEE_FLOAT
    static constexpr std::array<std::uint8_t, 16> kFloat = {0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};
    std::memcpy(at, kFloat.data(), kFloat.size()), at += kFloat.size();
    std::memcpy(at, "data", 4), at += 4;
    Put(at, data, 4);
    std::fseek(file, 0, SEEK_SET);
    std::fwrite(header.data(), 1, header.size(), file);
}

} // namespace

WavWriter::~WavWriter() { Close(); }

bool WavWriter::Open(const std::filesystem::path &path, int rate, Speakers speakers) {
    Close();
#ifdef _WIN32
    file_ = _wfopen(path.c_str(), L"wb"); // the path as Windows has it, whatever its characters
#else
    file_ = std::fopen(path.c_str(), "wb");
#endif
    if (file_ == nullptr) {
        return false;
    }
    rate_ = rate;
    speakers_ = speakers;
    bytes_ = 0;
    PutHeader(file_, rate_, speakers_, 0); // finished with its length when closed
    return true;
}

void WavWriter::Write(std::span<const float> frames) {
    if (file_ != nullptr && !frames.empty()) {
        std::fwrite(frames.data(), sizeof(float), frames.size(), file_);
        bytes_ += frames.size_bytes();
    }
}

void WavWriter::Close() {
    if (file_ == nullptr) {
        return;
    }
    PutHeader(file_, rate_, speakers_, bytes_);
    std::fclose(file_);
    file_ = nullptr;
}

} // namespace noktus::audio
