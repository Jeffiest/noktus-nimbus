// Recordings decoded with dr_wav, dr_flac and stb_vorbis (third_party, their READMEs): whole, from memory, to floats.
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "noktus/audio.hpp"

#define DR_WAV_IMPLEMENTATION
#define DR_WAV_NO_STDIO
#include "dr_wav.h"
#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_STDIO
#include "dr_flac.h"
#define STB_VORBIS_NO_PUSHDATA_API
#define STB_VORBIS_NO_STDIO
#include "stb_vorbis.c"
#undef L
#undef C
#undef R

namespace noktus::audio {

namespace {

bool Starts(std::span<const std::uint8_t> bytes, std::size_t at, const char *tag) {
    const std::size_t length = std::strlen(tag);
    return bytes.size() >= at + length && std::memcmp(bytes.data() + at, tag, length) == 0;
}

// Interleaved frames of any channel count, one or two kept: the left, and the right where there's more than one (its place in the file's order).
template <typename Value>
std::shared_ptr<Samples> Kept(const Value *data, std::uint64_t frames, unsigned channels, unsigned rate, unsigned right, float scale) {
    auto       samples = std::make_shared<Samples>();
    const auto kept = std::min(channels, 2u);
    samples->rate = static_cast<int>(rate);
    samples->channels = static_cast<int>(kept);
    samples->data.resize(static_cast<std::size_t>(frames) * kept);
    for (std::uint64_t f = 0; f < frames; f++) {
        samples->data[static_cast<std::size_t>(f) * kept] = static_cast<float>(data[f * channels]) * scale;
        if (kept == 2) {
            samples->data[static_cast<std::size_t>(f) * 2 + 1] = static_cast<float>(data[f * channels + right]) * scale;
        }
    }
    return samples;
}

std::shared_ptr<Samples> Fail(std::string *error, const char *why) {
    if (error != nullptr) {
        *error = why;
    }
    return nullptr;
}

// Each decoder's own buffer, let go of by its own free, however the decoding ends.
struct WavFree {
    void operator()(float *data) const { drwav_free(data, nullptr); }
};

struct FlacFree {
    void operator()(float *data) const { drflac_free(data, nullptr); }
};

struct CFree {
    void operator()(short *data) const { std::free(data); }
};

} // namespace

std::shared_ptr<Samples> DecodeRecording(std::span<const std::uint8_t> bytes, std::string *error) {
    // WAV and FLAC order their channels front left, front right, ...: the first two are the front pair.
    if (Starts(bytes, 0, "RIFF") && Starts(bytes, 8, "WAVE")) {
        unsigned int                          channels = 0;
        unsigned int                          rate = 0;
        drwav_uint64                          frames = 0;
        const std::unique_ptr<float, WavFree> data(
            drwav_open_memory_and_read_pcm_frames_f32(bytes.data(), bytes.size(), &channels, &rate, &frames, nullptr));
        if (data == nullptr || channels == 0 || rate == 0 || frames == 0) {
            return Fail(error, "not a WAV this can read");
        }
        return Kept(data.get(), frames, channels, rate, 1, 1.0f);
    }
    if (Starts(bytes, 0, "fLaC")) {
        unsigned int                           channels = 0;
        unsigned int                           rate = 0;
        drflac_uint64                          frames = 0;
        const std::unique_ptr<float, FlacFree> data(
            drflac_open_memory_and_read_pcm_frames_f32(bytes.data(), bytes.size(), &channels, &rate, &frames, nullptr));
        if (data == nullptr || channels == 0 || rate == 0 || frames == 0) {
            return Fail(error, "not a FLAC this can read");
        }
        return Kept(data.get(), frames, channels, rate, 1, 1.0f);
    }
    if (Starts(bytes, 0, "OggS")) {
        int                                 channels = 0;
        int                                 rate = 0;
        short                              *raw = nullptr;
        const int                           frames = stb_vorbis_decode_memory(bytes.data(), static_cast<int>(std::min<std::size_t>(bytes.size(), 0x7FFFFFFF)), &channels, &rate, &raw);
        const std::unique_ptr<short, CFree> data(raw);
        if (frames <= 0 || data == nullptr || channels <= 0 || rate <= 0) {
            return Fail(error, "not an Ogg Vorbis this can read");
        }
        // Vorbis orders three channels and more left, centre, right, ...: its front pair is the first and the third.
        return Kept(data.get(), static_cast<std::uint64_t>(frames), static_cast<unsigned>(channels), static_cast<unsigned>(rate), channels >= 3 ? 2u : 1u,
                    1.0f / 32768.0f);
    }
    return Fail(error, "not a WAV, FLAC or Ogg Vorbis");
}

} // namespace noktus::audio
