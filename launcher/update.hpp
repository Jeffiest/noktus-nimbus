#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

namespace noktus::launcher {

/** This build's release version (NOKTUS_RELEASE_VERSION, set when a release is built), or empty for a developer's build. */
std::string LauncherVersion();

/**
 * Which releases a player follows (docs/LAUNCHER_PLAN.md, "Channels"). Stable: the releases GitHub doesn't mark as pre-releases. Nightly:
 * those and the pre-releases, the nightly builds and any beta or release candidate published as one. Neither ever offers an older version
 * than the one running: a player on a nightly who picks Stable stays on it until a stable release passes it.
 */
enum class Channel { Stable, Nightly };

/** The channel a player follows until they pick one: Nightly in a nightly build (its version names "nightly"), Stable otherwise. */
Channel DefaultChannel();
/** "stable" or "nightly", as the launcher's settings and its console options spell them. */
const char *ChannelName(Channel channel);
std::optional<Channel> ParseChannel(std::string_view name);

/** A published release, as GitHub describes it, with the file of it for this system. */
struct Release {
    std::string   tag;   // its version, as tagged
    std::string   name;  // its title, the tag if it has none
    std::string   notes; // what's new, in GitHub's Markdown
    std::string   page;  // its page on GitHub
    std::string   asset_name;
    std::string   asset_url;
    std::string   sha256; // the asset's digest as GitHub gives it, lower-case hex
    std::uint64_t asset_size = 0;
};

/**
 * Updates the launcher's own folder, the release it came in, from SirFancyBacon/noktus-nimbus's GitHub releases (docs/LAUNCHER_PLAN.md,
 * slice 9): looks for a newer one, downloads its file for this system and checks it against GitHub's SHA-256, and puts it in place only when
 * asked, each step on a thread of its own. Only the files the old and new releases' release.json name are moved or deleted: the player's
 * data, saves and datapacks, and anything else beside them, never are, and a folder without release.json isn't updated at all.
 */
class Updater {
public:
    enum class State {
        Unsupported, // see why_unsupported()
        Idle,
        Checking,
        UpToDate,    // note() says why there's nothing to install
        Available,   // release() is newer, with a file for this system
        Downloading,
        Ready,       // downloaded and checked
        Installing,
        Done,        // in place: the launcher should start again (RestartLauncher)
        Failed,      // failure() says why
    };

    /** For the release in `folder`, the launcher's own (Places::folder). */
    explicit Updater(std::filesystem::path folder);
    Updater(const Updater &) = delete;
    Updater &operator=(const Updater &) = delete;
    ~Updater();

    void Check(Channel channel); // from Idle, UpToDate, Available or Failed: not once Ready or Done
    void Download(); // once a release is known: Available, or Failed after
    void Install();  // from Ready
    /** Stops a check or download, which can be started again; an install stops only while it's unpacking, before anything is replaced. */
    void Stop();
    /** Takes what the work has done since. Call once a frame. */
    void Poll();

    State              state() const { return state_; }
    bool               busy() const { return state_ == State::Checking || state_ == State::Downloading || state_ == State::Installing; }
    const Release     &release() const { return release_; }
    float              progress() const; // the download's or the install's share done, 0 to 1
    const std::string &note() const { return note_; }
    const std::string &failure() const { return failure_; }
    const std::string &why_unsupported() const { return why_unsupported_; }

private:
    struct Outcome {
        State                  state = State::Failed;
        std::string            words; // the note, or the failure
        std::optional<Release> release;
    };

    void Run(State state, std::function<Outcome()> work);
    void Apply();

    std::filesystem::path folder_;
    State                 state_ = State::Idle;
    Release               release_;
    std::string           note_;
    std::string           failure_;
    std::string           why_unsupported_;

    // The work, on its thread, which is declared last below: what it uses goes after it has been joined.
    std::atomic<bool>          worker_done_ = false;
    std::atomic<bool>          worker_stop_ = false;
    std::atomic<std::uint64_t> done_ = 0;
    std::atomic<std::uint64_t> total_ = 0;
    std::mutex                 worker_lock_; // what follows
    std::optional<Outcome>     outcome_;

    std::jthread worker_;
};

/**
 * Called first thing at each start, in a release's folder only: an install stopped part way is undone, file for file, and what an update left
 * in its own folder (.noktus-update) goes, the old files among them, which on Windows can't be while a program runs from them.
 */
void TidyAfterUpdate(const std::filesystem::path &folder);

/** Starts the launcher at `launcher` again, the new one once an update is Done; the caller then quits. False, with the reason, if it can't. */
bool RestartLauncher(const std::filesystem::path &launcher, std::string &error);

/**
 * --check-update: says whether there's a newer release (status 3 if there is, 0 if not). --update: checks, downloads and installs it without
 * starting anything (0 once it's in, or there's none). 1 if either fails, 2 if this build doesn't update. Either takes --channel stable or
 * nightly after it; without, the build's own (DefaultChannel), whatever the player picked in the window.
 * --write-release-manifest <folder> <version> <top-level item>...: writes <folder>/release.json naming every regular file at or under the
 * items named, for a release being made (0, or 1 with the reason). Nothing if the arguments aren't one of these, for main to carry on.
 */
std::optional<int> UpdateFromConsole(int argc, char **argv);

} // namespace noktus::launcher
