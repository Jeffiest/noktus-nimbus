#include "audio/device.hpp"

#include <SDL3/SDL.h>

#include <algorithm>

namespace noktus::audio {

namespace {

constexpr std::size_t kChunkFrames = 1024; // filled a chunk at a time, from a buffer made beforehand

} // namespace

Device::~Device() { Close(); }

bool Device::Open(int rate, std::size_t channels, Fill fill) {
    Close();
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        return false;
    }
    rate_ = rate;
    channels_ = channels;
    fill_ = std::move(fill);
    chunk_.assign(kChunkFrames * 8, 0.0f);
    const SDL_AudioSpec spec = {SDL_AUDIO_F32, static_cast<int>(channels_), rate_};
    stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, &Device::Feed, this);
    if (stream_ == nullptr) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return false;
    }
    SDL_ResumeAudioStreamDevice(stream_);
    return true;
}

void Device::Feed(void *self, SDL_AudioStream *stream, int additional, int) {
    auto             &device = *static_cast<Device *>(self);
    const std::size_t channels = device.channels_;
    const std::size_t bytes_per_frame = sizeof(float) * channels;
    std::size_t       frames = (static_cast<std::size_t>(std::max(additional, 0)) + bytes_per_frame - 1) / bytes_per_frame;
    while (frames > 0) {
        const std::size_t now = std::min(frames, kChunkFrames);
        const std::span<float> chunk(device.chunk_.data(), now * channels);
        device.fill_(chunk, channels);
        SDL_PutAudioStreamData(stream, chunk.data(), static_cast<int>(chunk.size_bytes()));
        frames -= now;
    }
}

void Device::SetChannels(std::size_t channels, const std::function<void()> &with_it) {
    if (stream_ == nullptr) {
        channels_ = channels;
        with_it();
        return;
    }
    // Locked, so no fill runs between the stream taking the new layout and what fills it learning of it.
    SDL_LockAudioStream(stream_);
    channels_ = channels;
    const SDL_AudioSpec spec = {SDL_AUDIO_F32, static_cast<int>(channels_), rate_};
    SDL_SetAudioStreamFormat(stream_, &spec, nullptr);
    SDL_ClearAudioStream(stream_);
    with_it();
    SDL_UnlockAudioStream(stream_);
}

void Device::Pause(bool paused) {
    if (stream_ == nullptr) {
        return;
    }
    if (paused) {
        SDL_PauseAudioStreamDevice(stream_);
    } else {
        SDL_ResumeAudioStreamDevice(stream_);
    }
}

void Device::Close() {
    if (stream_ == nullptr) {
        return;
    }
    SDL_DestroyAudioStream(stream_); // stops its thread before returning
    stream_ = nullptr;
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

} // namespace noktus::audio
