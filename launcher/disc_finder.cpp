#include "disc_finder.hpp"

#include <array>
#include <span>
#include <string>
#include <system_error>
#include <utility>

#include "disc_search.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace noktus::launcher {

namespace fs = std::filesystem;

namespace {

std::vector<fs::path> Look(const Places &places, std::stop_token stop) {
    // The game's own folders aren't a disc, even holding a copy of one: an unfinished setup keeps the disc's files it copied.
    const std::array<fs::path, 5> own = {places.data, Unfinished(places.data), places.save, places.packs, places.shipped_packs};
    // The game's folder and one level in: an image put beside the game, or in a folder of its own there.
    std::vector<fs::path> found = convert::FindDiscs(std::span(&places.folder, 1), 1, own, stop);
#ifdef _WIN32
    // A disc in a drive, or an image Windows has mounted, which it gives a drive letter of the same kind. An empty drive is passed over without
    // Windows asking for a disc.
    std::vector<fs::path> drives;
    const DWORD           letters = GetLogicalDrives();
    for (int letter = 0; letter < 26; letter++) {
        const std::wstring root = std::wstring(1, static_cast<wchar_t>(L'A' + letter)) + L":\\";
        if ((letters & (1u << letter)) != 0 && GetDriveTypeW(root.c_str()) == DRIVE_CDROM) {
            drives.emplace_back(root);
        }
    }
    DWORD before = 0;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS, &before);
    std::vector<fs::path> on_drives = convert::FindDiscs(drives, 0, own, stop);
    SetThreadErrorMode(before, nullptr);
#else
    // Where the desktop mounts a disc or an image, per user: /run/media/<user>/<label> on most systems, /media/<user>/<label> on Debian's
    // and Ubuntu's.
    const std::array<fs::path, 2> mounts = {fs::path("/run/media"), fs::path("/media")};
    std::vector<fs::path>         on_drives = convert::FindDiscs(mounts, 2, own, stop);
#endif
    for (fs::path &disc : on_drives) {
        bool seen = false;
        for (const fs::path &known : found) {
            std::error_code error;
            seen = seen || fs::equivalent(known, disc, error);
        }
        if (!seen) {
            found.push_back(std::move(disc));
        }
    }
    return found;
}

} // namespace

void DiscFinder::Start(const Places &places) {
    if (started_) {
        return;
    }
    started_ = true;
    // Closing the launcher asks it to stop, so a slow drive holds the window up no longer than the disc it's reading.
    worker_ = std::jthread([this, places](std::stop_token stop) {
        found_ = Look(places, stop);
        done_.store(true, std::memory_order_release);
    });
}

} // namespace noktus::launcher
