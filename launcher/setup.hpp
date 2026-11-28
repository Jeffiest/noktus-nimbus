#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "places.hpp"
#include "raw.hpp"

namespace noktus::launcher {

/**
 * Sets the game's data up from the player's disc, stage by stage (docs/LAUNCHER_PLAN.md): Noktus's converter, each stage on a thread of its own.
 * The data is built beside its place and moved in only when whole, so an interrupted setup never looks finished, and the next one carries on
 * from the stages it finished and the files already copied.
 */
class Setup {
public:
    enum class State { Idle, Running, Done, Failed, Stopped };

    /** The disc's files; textures; models; gameplay documents; sound; packing; putting the data in place. */
    static constexpr int kStages = 7;

    Setup() = default;
    Setup(const Setup &) = delete;
    Setup &operator=(const Setup &) = delete;
    ~Setup();

    /**
     * Starts converting the disc at `disc` (an image or a folder holding DATA.DAT and DATA.HD2), packing the data into data.zip if `pack`.
     * False, with the reason, if it can't start.
     */
    bool Start(const Places &places, const std::filesystem::path &disc, bool pack, std::string &error);

    /** Takes what the stages have said since, and moves on as each ends. Call once a frame. */
    void Poll();

    /** Stops the setup. What it had copied stays for the next setup to carry on from. */
    void Stop();

    State                           state() const { return state_; }
    int                             stage() const { return stage_; } // 1 to kStages while running
    float                           done() const;                    // the whole setup's share done, 0 to 1, as near as can be told
    const std::string              &doing() const { return doing_; } // the stage under way, in words
    const std::string              &failure() const { return failure_; }
    const std::vector<std::string> &said() const { return said_; }   // what the stages said, the last few hundred lines
    std::size_t                     heard() const { return heard_; } // how many lines they've said in all

private:
    void Advance();
    void Begin(int stage);
    void RunOnWorker(std::function<void(const convert::Report &)> work);
    void Heard(std::string line);
    void Fail(std::string why);
    void PutInPlace();

    Places                places_;
    std::filesystem::path disc_;
    std::string           build_; // which build the stages were done by, for the next setup to carry on from only its own
    bool                  pack_ = true;
    State                 state_ = State::Idle;
    int                   stage_ = 0;
    std::string           doing_;
    std::string           failure_;
    std::vector<std::string> said_;
    std::size_t              heard_ = 0;

    // The converter's stage, on its thread, which is declared last below: what it uses goes after it has been joined.
    std::atomic<bool>          worker_done_ = false;
    std::atomic<bool>          worker_stop_ = false;
    std::atomic<std::uint64_t> copied_ = 0;
    std::atomic<std::uint64_t> to_copy_ = 0;
    std::mutex                 worker_lock_; // what follows
    std::vector<std::string>   worker_said_;
    std::string                worker_failure_;

    std::jthread worker_;
};

} // namespace noktus::launcher
