#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "places.hpp"

struct SDL_Process;

namespace noktus::launcher {

/**
 * Sets the game's data up from the player's disc, as a separate program the window keeps answering beside: dcdata's extract today, the
 * converter's stages as each replaces it (docs/LAUNCHER_PLAN.md). The data is built beside its place and moved in only when whole, so an
 * interrupted setup never looks finished, and the next one carries on from the files it had already copied.
 */
class Setup {
public:
    enum class State { Idle, Running, Done, Failed, Stopped };

    /** The stages dcdata reports, in its order: the disc's files, textures and models, gameplay, sound, and moving the data into place. */
    static constexpr int kStages = 5;

    Setup() = default;
    Setup(const Setup &) = delete;
    Setup &operator=(const Setup &) = delete;
    ~Setup();

    /** Starts converting the disc at `disc` (an image or a folder holding DATA.DAT and DATA.HD2). False, with the reason, if it can't start. */
    bool Start(const Places &places, const std::filesystem::path &disc, std::string &error);

    /** Takes what the converter has said since, and finishes up once it has stopped. Call once a frame. */
    void Poll();

    /** Stops the converter. What it had copied stays for the next setup to carry on from. */
    void Stop();

    State                           state() const { return state_; }
    int                             stage() const { return stage_; }  // 0 until the first is under way
    const std::string              &doing() const { return doing_; }  // the stage under way, in words
    const std::string              &failure() const { return failure_; }
    const std::vector<std::string> &said() const { return said_; } // the converter's own lines, the last few hundred
    std::size_t                     heard() const { return heard_; } // how many lines it has said in all

private:
    void Heard(std::string line);
    void Finish(int status);
    void Clear(bool whole);

    SDL_Process             *process_ = nullptr;
    Places                   places_;
    State                    state_ = State::Idle;
    int                      stage_ = 0;
    std::string              doing_;
    std::string              failure_;
    std::string              pending_; // a line not yet ended
    std::vector<std::string> said_;
    std::size_t              heard_ = 0;
};

} // namespace noktus::launcher
