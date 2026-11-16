#pragma once

// The system's default output, through SDL: 32-bit float frames in Speakers' channel order, asked for on SDL's own thread.

#include <cstddef>
#include <functional>
#include <span>
#include <vector>

struct SDL_AudioStream;

namespace noktus::audio {

class Device {
public:
    // Fills the frames given, interleaved, with as many channels as the device was last given. Called on SDL's thread, with the stream locked.
    using Fill = std::function<void(std::span<float> frames, std::size_t channels)>;

    Device() = default;
    Device(const Device &) = delete;
    Device &operator=(const Device &) = delete;
    ~Device();

    bool Open(int rate, std::size_t channels, Fill fill);
    // From the next fill, this many channels: changed with the stream locked, along with whatever else must change with it.
    void SetChannels(std::size_t channels, const std::function<void()> &with_it);
    void Pause(bool paused);
    void Close();

private:
    static void Feed(void *self, SDL_AudioStream *stream, int additional, int total);

    SDL_AudioStream   *stream_ = nullptr;
    int                rate_ = 0;
    std::size_t        channels_ = 2;
    Fill               fill_;
    std::vector<float> chunk_;
};

} // namespace noktus::audio
