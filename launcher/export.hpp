#pragma once

// The textures exported as PNG for mod makers (noktus-convert export-png, convert/export_png.hpp), on a thread of its own.

#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

namespace noktus::launcher {

class Export {
public:
    enum class State { Idle, Running, Done, Failed };

    Export() = default;
    Export(const Export &) = delete;
    Export &operator=(const Export &) = delete;
    ~Export();

    /** Exports `data` (a data folder or data.zip) into a new folder in `into`. False, with the reason, if it can't start. */
    bool Start(const std::filesystem::path &data, const std::filesystem::path &into, std::string &error);
    void Stop();
    /** Takes what the work has done since. Call once a frame. */
    void Poll();

    State              state() const { return state_; }
    float              progress() const;
    const std::string &words() const { return words_; } // where it went once Done, why once Failed

private:
    State                      state_ = State::Idle;
    std::string                words_;
    std::atomic<std::uint64_t> done_ = 0;
    std::atomic<std::uint64_t> total_ = 0;
    std::atomic<bool>          stop_ = false;
    std::atomic<bool>          finished_ = false;
    std::mutex                 lock_; // what follows
    bool                       failed_ = false;
    std::string                result_;
    std::jthread               worker_; // last: joined before what it uses goes
};

} // namespace noktus::launcher
