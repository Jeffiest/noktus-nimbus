#pragma once

#include <atomic>
#include <filesystem>
#include <thread>
#include <vector>

#include "places.hpp"

namespace noktus::launcher {

/**
 * Looks for the player's disc, on a thread of its own, so a first setup can start without asking: beside the game and in its folders, and in
 * the discs inserted or mounted (the owner, 2026-11-29: not the player's home folders). Only a disc the game can be set up from counts.
 */
class DiscFinder {
public:
    DiscFinder() = default;
    DiscFinder(const DiscFinder &) = delete;
    DiscFinder &operator=(const DiscFinder &) = delete;

    void Start(const Places &places);

    bool looking() const { return started_ && !done_.load(std::memory_order_acquire); }
    bool done() const { return done_.load(std::memory_order_acquire); }

    /** What it found, once done. */
    const std::vector<std::filesystem::path> &found() const { return found_; }

private:
    bool                               started_ = false;
    std::atomic<bool>                  done_ = false;
    std::vector<std::filesystem::path> found_; // the thread's until done_
    std::jthread                       worker_;
};

} // namespace noktus::launcher
