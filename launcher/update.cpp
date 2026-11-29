#include "update.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <format>
#include <fstream>
#include <iterator>
#include <set>
#include <string_view>
#include <system_error>
#include <vector>

#include <nlohmann/json.hpp>

#include "http.hpp"
#include "places.hpp"
#include "sha256.hpp"
#include "unzip.hpp"

namespace noktus::launcher {

namespace fs = std::filesystem;

namespace {

#ifndef NOKTUS_RELEASE_VERSION
#define NOKTUS_RELEASE_VERSION ""
#endif

constexpr const char *kRepository = "SirFancyBacon/noktus-nimbus";
constexpr const char *kApi = "https://api.github.com";
// A test's own server in GitHub's place, which may be plain http: NOKTUS_UPDATE_API=http://127.0.0.1:8000.
constexpr const char *kApiOverride = "NOKTUS_UPDATE_API";
constexpr const char *kNoStable = "There's no stable release yet, only nightly builds and other pre-releases: choose Nightly to follow them.";
constexpr std::size_t kListed = 30;                              // releases on the page asked for, the newest
constexpr std::size_t kMostDescription = std::size_t{16} << 20; // those, each's notes at most 125,000 characters

#ifdef _WIN32
constexpr const char *kExecutableSuffix = ".exe";
#else
constexpr const char *kExecutableSuffix = "";
#endif

// Which of a release's files is this system's: the one whose name ends so. One ZIP for each, its files at its top as they lie in the release
// folder: Windows has no other archive built in, and one format means one reader here.
constexpr std::string_view PlatformSuffix() {
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
    return "windows-x64.zip";
#elif defined(__linux__) && defined(__x86_64__)
    return "linux-x64.zip";
#else
    return "";
#endif
}

// Where an update works, in the release folder: a name no player gives a folder. Only what's named here is ever made or deleted in it.
constexpr const char *kWorkFolder = ".noktus-update";
constexpr const char *kStaging = "new";       // the release unpacked
constexpr const char *kSwapping = "swapping"; // the list of what an install is moving, while it moves
constexpr const char *kDropped = "dropped";   // new files an interrupted install's undoing took out
constexpr const char *kAsides = "old-";       // + a stamp: the old files an install moved out, deleted once nothing runs from them

// What says a folder is a release, and which files are the release's own: everything else in it is the player's and never touched.
constexpr const char *kManifest = "release.json";

std::string Lower(std::string_view text) {
    std::string lower(text);
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower;
}

// What the player's, never the release's, at the release folder's top, compared as Windows compares names: the data (a folder, data.zip, and
// what a setup keeps beside them, all "data."), the saves, the datapacks, and the update's own folder.
bool Players(std::string_view top) {
    const std::string name = Lower(top);
    return name == "data" || name.starts_with("data.") || name == "save" || name == "datapacks" || name == kWorkFolder;
}

// --- Versions ---

struct Version {
    std::vector<std::uint32_t> numbers;
    std::vector<std::string>   pre; // "-beta.2": a pre-release, before the version it leads to
};

// "1.2", "v1.2.3", "1.2.3-rc.1"; build data after '+' is ignored, as semantic versioning says.
std::optional<Version> ParseVersion(std::string_view text) {
    if (!text.empty() && (text.front() == 'v' || text.front() == 'V')) {
        text.remove_prefix(1);
    }
    text = text.substr(0, text.find('+'));
    const std::size_t dash = text.find('-');
    const auto        split = [](std::string_view rest) {
        std::vector<std::string_view> parts;
        for (std::size_t at = 0;;) {
            const std::size_t dot = rest.find('.', at);
            parts.push_back(rest.substr(at, dot - at));
            if (dot == std::string_view::npos) {
                return parts;
            }
            at = dot + 1;
        }
    };
    Version version;
    for (const std::string_view part : split(text.substr(0, dash))) {
        if (part.empty() || part.size() > 9 || !std::ranges::all_of(part, [](unsigned char c) { return std::isdigit(c) != 0; })) {
            return std::nullopt;
        }
        version.numbers.push_back(static_cast<std::uint32_t>(std::stoul(std::string(part))));
    }
    if (dash != std::string_view::npos) {
        for (const std::string_view part : split(text.substr(dash + 1))) {
            if (part.empty() || !std::ranges::all_of(part, [](unsigned char c) { return std::isalnum(c) != 0 || c == '-'; })) {
                return std::nullopt;
            }
            version.pre.emplace_back(part);
        }
    }
    return version;
}

int Compare(const Version &a, const Version &b) {
    for (std::size_t i = 0; i < std::max(a.numbers.size(), b.numbers.size()); i++) {
        const std::uint32_t x = i < a.numbers.size() ? a.numbers[i] : 0;
        const std::uint32_t y = i < b.numbers.size() ? b.numbers[i] : 0;
        if (x != y) {
            return x < y ? -1 : 1;
        }
    }
    if (a.pre.empty() != b.pre.empty()) {
        return a.pre.empty() ? 1 : -1;
    }
    // Semantic versioning's order: numbers by value and before words, words by their characters, and a shorter list first.
    for (std::size_t i = 0; i < std::min(a.pre.size(), b.pre.size()); i++) {
        const auto numeric = [](const std::string &part) { return std::ranges::all_of(part, [](unsigned char c) { return std::isdigit(c) != 0; }); };
        const bool x_number = numeric(a.pre[i]);
        const bool y_number = numeric(b.pre[i]);
        if (x_number && y_number) {
            if (a.pre[i].size() != b.pre[i].size()) {
                return a.pre[i].size() < b.pre[i].size() ? -1 : 1;
            }
        } else if (x_number != y_number) {
            return x_number ? -1 : 1;
        }
        if (a.pre[i] != b.pre[i]) {
            return a.pre[i] < b.pre[i] ? -1 : 1;
        }
    }
    return a.pre.size() == b.pre.size() ? 0 : a.pre.size() < b.pre.size() ? -1 : 1;
}

// --- Requests ---

bool Testing() {
    const char *test = SDL_getenv(kApiOverride);
    return test != nullptr && *test != '\0';
}

http::Request MakeRequest(std::string url, const char *accept) {
    http::Request request;
    request.url = std::move(url);
    request.user_agent = "noktus-launcher/" + LauncherVersion();
    request.headers = {std::string("Accept: ") + accept};
    request.allow_http = Testing();
    return request;
}

std::string Api() {
    std::string api = Testing() ? SDL_getenv(kApiOverride) : kApi;
    while (api.ends_with('/')) {
        api.pop_back();
    }
    return api;
}

// GitHub's own words for a refusal, when it gives them.
std::string GithubSays(const std::string &body) {
    try {
        const nlohmann::json answer = nlohmann::json::parse(body);
        if (answer.is_object() && answer.contains("message") && answer["message"].is_string()) {
            return ": " + answer["message"].get<std::string>();
        }
    } catch (const std::exception &) {
    }
    return {};
}

std::string Text(const nlohmann::json &object, const char *key) {
    const auto found = object.find(key);
    return found != object.end() && found->is_string() ? found->get<std::string>() : std::string();
}

bool IsHex(std::string_view text) {
    return std::ranges::all_of(text, [](unsigned char c) { return std::isdigit(c) != 0 || (c >= 'a' && c <= 'f'); });
}

std::string Size(std::uint64_t bytes) {
    return bytes >= 1'000'000 ? std::format("{:.1f} MB", static_cast<double>(bytes) / 1e6) : std::format("{} KB", (bytes + 999) / 1000);
}

// --- Installing ---

// The top of a relative '/' path: what goes aside and in as one.
std::string_view TopOf(std::string_view name) {
    return name.substr(0, name.find('/'));
}

// One name, with nothing below it, by its UTF-8: everything under the release folder is named so.
fs::path Under(const fs::path &folder, std::string_view name) {
    return folder / FromUtf8(name);
}

// --- The release's manifest ---

struct Manifest {
    std::string              version;
    std::vector<std::string> files; // every file of the release but release.json, '/' between parts
};

std::optional<Manifest> ParseManifest(std::string_view text, std::string &why) {
    nlohmann::json document;
    try {
        document = nlohmann::json::parse(text);
    } catch (const std::exception &) {
        why = "it isn't JSON";
        return std::nullopt;
    }
    if (!document.is_object() || !document.contains("schema_version") || document["schema_version"] != 1 || Text(document, "kind") != "release" ||
        !document.contains("files") || !document["files"].is_array()) {
        why = "it isn't a release's";
        return std::nullopt;
    }
    Manifest          manifest;
    std::set<std::string> seen;
    manifest.version = Text(document, "version");
    for (const nlohmann::json &file : document["files"]) {
        const std::string name = file.is_string() ? file.get<std::string>() : std::string();
        // Each a safe, plain path, none the player's, none twice (as Windows compares names).
        if (SafeName(name) != name || Players(TopOf(name)) || Lower(name) == kManifest || !seen.insert(Lower(name)).second) {
            why = "it names a file a release can't have (" + name + ")";
            return std::nullopt;
        }
        manifest.files.push_back(name);
    }
    return manifest;
}

std::optional<Manifest> ReadManifest(const fs::path &folder) {
    std::ifstream stream(folder / kManifest, std::ios::binary);
    if (!stream) {
        return std::nullopt;
    }
    const std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    std::string       why;
    return ParseManifest(text, why);
}

// The folders above a file, deepest first, as '/' paths.
std::vector<std::string> FoldersAbove(std::string_view name) {
    std::vector<std::string> folders;
    for (std::size_t slash = name.rfind('/'); slash != std::string_view::npos && slash > 0; slash = name.rfind('/', slash - 1)) {
        folders.emplace_back(name.substr(0, slash));
    }
    return folders;
}

// A folder the release had, once a file in it has gone: removed only if nothing at all is left in it.
void RemoveIfEmpty(const fs::path &folder, std::string_view name) {
    for (const std::string &above : FoldersAbove(name)) {
        std::error_code error;
        if (!fs::is_directory(fs::symlink_status(Under(folder, above), error)) || !fs::is_empty(Under(folder, above), error) || error) {
            return;
        }
        fs::remove(Under(folder, above), error);
    }
}

// Moves a file to `to`, making the folders it goes in.
void MoveFile(const fs::path &from, const fs::path &to, std::error_code &error) {
    fs::create_directories(to.parent_path(), error);
    if (!error) {
        fs::rename(from, to, error);
    }
}

// Windows's antivirus holds a file it has just seen written for a moment, refusing to let it move: a step that fails is tried again, for up
// to a second, before it counts.
void Patiently(const std::function<void(std::error_code &)> &step, std::error_code &error) {
    for (int attempt = 0; attempt < 10; attempt++) {
        if (attempt > 0) {
            SDL_Delay(100);
        }
        error.clear();
        step(error);
        if (!error) {
            return;
        }
    }
}

bool Exists(const fs::path &path) {
    std::error_code error;
    return fs::symlink_status(path, error).type() != fs::file_type::not_found;
}

} // namespace

std::string LauncherVersion() {
    return NOKTUS_RELEASE_VERSION;
}

Channel DefaultChannel() {
    const std::optional<Version> version = ParseVersion(LauncherVersion());
    if (version && std::ranges::any_of(version->pre, [](const std::string &part) { return Lower(part) == "nightly"; })) {
        return Channel::Nightly;
    }
    return Channel::Stable;
}

const char *ChannelName(Channel channel) {
    return channel == Channel::Nightly ? "nightly" : "stable";
}

std::optional<Channel> ParseChannel(std::string_view name) {
    if (name == "stable") {
        return Channel::Stable;
    }
    if (name == "nightly") {
        return Channel::Nightly;
    }
    return std::nullopt;
}

Updater::Updater(fs::path folder) : folder_(std::move(folder)) {
    const std::string version = LauncherVersion();
    std::string       why;
    if (version.empty()) {
        why_unsupported_ = "This is a developer's build, with no release version to compare.";
    } else if (!ParseVersion(version)) {
        why_unsupported_ = "This build's version, " + version + ", can't be read.";
    } else if (const char *flatpak = SDL_getenv("FLATPAK_ID"); flatpak != nullptr && *flatpak != '\0') {
        why_unsupported_ = "This is the Flatpak. A newer version comes as a new .flatpak file from the Releases page: "
                           "github.com/SirFancyBacon/noktus-nimbus/releases";
    } else if (PlatformSuffix().empty()) {
        why_unsupported_ = "There are no releases for this system.";
    } else if (!http::Available(why)) {
        why_unsupported_ = "Updates can't be looked for: " + why + ".";
    } else if (!ReadManifest(folder_)) {
        // A release unpacked into a folder of other things (Downloads) would otherwise have them taken for its own.
        why_unsupported_ = "This folder wasn't made by a release: it has no release.json, so the launcher can't tell its files from yours.";
    }
    if (!why_unsupported_.empty()) {
        state_ = State::Unsupported;
    }
}

Updater::~Updater() {
    if (worker_.joinable()) {
        worker_stop_ = true;
        worker_.join();
    }
}

void Updater::Run(State state, std::function<Outcome()> work) {
    if (worker_.joinable()) {
        worker_.join();
    }
    state_ = state;
    note_.clear();
    failure_.clear();
    worker_done_ = false;
    worker_stop_ = false;
    done_ = 0;
    total_ = 0;
    outcome_.reset();
    worker_ = std::jthread([this, work = std::move(work)] {
        Outcome outcome;
        try {
            outcome = work();
        } catch (const std::exception &error) {
            outcome = {State::Failed, error.what(), std::nullopt};
        }
        {
            std::lock_guard lock(worker_lock_);
            outcome_ = std::move(outcome);
        }
        worker_done_ = true;
    });
}

void Updater::Poll() {
    if (busy() && worker_done_) {
        Apply();
    }
}

void Updater::Apply() {
    if (worker_.joinable()) {
        worker_.join();
    }
    std::optional<Outcome> outcome;
    {
        std::lock_guard lock(worker_lock_);
        outcome.swap(outcome_);
    }
    if (!outcome) {
        return;
    }
    state_ = outcome->state;
    (state_ == State::Failed ? failure_ : note_) = std::move(outcome->words);
    if (outcome->release) {
        release_ = std::move(*outcome->release);
    }
}

void Updater::Stop() {
    if (busy()) {
        worker_stop_ = true;
        Apply();
    }
}

float Updater::progress() const {
    if (state_ == State::Ready || state_ == State::Done) {
        return 1.0f;
    }
    const std::uint64_t total = total_;
    return total > 0 ? std::min(1.0f, static_cast<float>(done_) / static_cast<float>(total)) : 0.0f;
}

void Updater::Check(Channel channel) {
    // Not once a release is downloaded or in: the running launcher is the old one, which would offer the same release again.
    if (state_ != State::Idle && state_ != State::UpToDate && state_ != State::Available && state_ != State::Failed) {
        return;
    }
    release_ = {};
    Run(State::Checking, [this, channel] {
        // One of GitHub's answers about the releases, read, or what to say instead.
        const auto ask = [this](const std::string &path, nlohmann::json &answer) -> std::optional<Outcome> {
            long        status = 0;
            std::string body;
            std::string error;
            const auto  request = MakeRequest(std::format("{}/repos/{}/{}", Api(), kRepository, path), "application/vnd.github+json");
            if (!http::Get(request, kMostDescription, status, body, error, [this](std::uint64_t, std::uint64_t) { return !worker_stop_; })) {
                if (worker_stop_) {
                    return Outcome{State::Idle, {}, std::nullopt};
                }
                return Outcome{State::Failed, "Can't reach GitHub to look for updates: " + error + ".", std::nullopt};
            }
            // A private repository's releases are a 404 to anyone not signed in, as are a repository's that doesn't exist: it can't be told
            // from there being none. So is releases/latest where there's no stable release.
            if (status == 404) {
                return Outcome{State::UpToDate, "No releases found: none are published yet, or the repository isn't public.", std::nullopt};
            }
            if (status == 403 || status == 429) {
                return Outcome{State::Failed,
                               std::format("GitHub turned the request away for now ({}{}). It allows 60 an hour from each address: try again later.",
                                           status, GithubSays(body)),
                               std::nullopt};
            }
            if (status != 200) {
                return Outcome{State::Failed, std::format("GitHub answered {}{}.", status, GithubSays(body)), std::nullopt};
            }
            try {
                answer = nlohmann::json::parse(body);
            } catch (const std::exception &) {
                return Outcome{State::Failed, "GitHub's answer can't be read.", std::nullopt};
            }
            return std::nullopt;
        };
        nlohmann::json answer;
        if (auto said = ask(std::format("releases?per_page={}", kListed), answer)) {
            return std::move(*said);
        }
        if (!answer.is_array()) {
            return Outcome{State::Failed, "GitHub's answer can't be read.", std::nullopt};
        }
        // Stable follows what GitHub doesn't mark as a pre-release, so that whoever publishes a release says which players get it.
        const auto stable = [](const nlohmann::json &release) {
            const auto pre = release.find("prerelease");
            return pre != release.end() && pre->is_boolean() && !pre->get<bool>();
        };
        const auto drafted = [](const nlohmann::json &release) {
            return release.contains("draft") && release["draft"].is_boolean() && release["draft"].get<bool>();
        };
        // GitHub lists the newest first, a page of them: nightlies may fill it. The stable release GitHub calls the latest is then asked for
        // on its own.
        if (channel == Channel::Stable && answer.size() >= kListed &&
            std::ranges::none_of(answer, [&](const nlohmann::json &each) { return each.is_object() && stable(each) && !drafted(each); })) {
            nlohmann::json latest;
            if (auto said = ask("releases/latest", latest)) {
                // GitHub's 404 here: the list was there, so it's that there's no full release.
                if (said->state == State::UpToDate) {
                    said->words = kNoStable;
                }
                return std::move(*said);
            }
            if (!latest.is_object()) {
                return Outcome{State::Failed, "GitHub's answer can't be read.", std::nullopt};
            }
            answer = nlohmann::json::array({std::move(latest)});
        }
        // The newest release on the channel with a file for this system; drafts aren't released. The newest of all on it is kept too, to say
        // when there's one not yet built for this system.
        const auto assetOf = [](const nlohmann::json &release) -> const nlohmann::json * {
            if (const auto assets = release.find("assets"); assets != release.end() && assets->is_array()) {
                for (const nlohmann::json &each : *assets) {
                    if (each.is_object() && Text(each, "name").ends_with(PlatformSuffix())) {
                        return &each;
                    }
                }
            }
            return nullptr;
        };
        const nlohmann::json  *chosen = nullptr;
        std::optional<Version> chosen_version;
        std::optional<Version> newest_version;
        std::string            newest_tag;
        std::string            unreadable;
        bool                   any = false;
        bool                   off_channel = false; // pre-releases a Stable player doesn't follow
        for (const nlohmann::json &each : answer) {
            if (!each.is_object() || drafted(each)) {
                continue;
            }
            any = true;
            if (channel == Channel::Stable && !stable(each)) {
                off_channel = true;
                continue;
            }
            const std::string            tag = Text(each, "tag_name");
            const std::optional<Version> version = ParseVersion(tag);
            if (!version) {
                unreadable = tag; // one tagged otherwise isn't one of the game's releases
                continue;
            }
            if (!newest_version || Compare(*version, *newest_version) > 0) {
                newest_version = version;
                newest_tag = tag;
            }
            if (assetOf(each) != nullptr && (!chosen_version || Compare(*version, *chosen_version) > 0)) {
                chosen = &each;
                chosen_version = version;
            }
        }
        if (!any) {
            return Outcome{State::UpToDate, "No releases found: none are published yet, or the repository isn't public.", std::nullopt};
        }
        if (!newest_version && unreadable.empty() && off_channel) {
            return Outcome{State::UpToDate, kNoStable, std::nullopt};
        }
        if (!newest_version) {
            return Outcome{State::Failed, "The releases' versions can't be read (" + unreadable + ").", std::nullopt};
        }
        const Version current = *ParseVersion(LauncherVersion());
        if (chosen == nullptr || Compare(*chosen_version, current) <= 0) {
            if (Compare(*newest_version, current) > 0) {
                return Outcome{State::UpToDate, std::format("Version {} is out, but not yet for this system.", newest_tag), std::nullopt};
            }
            // A nightly player who moved to Stable: never offered an older version, which may not read what this one wrote.
            if (channel == Channel::Stable && !current.pre.empty() && Compare(*newest_version, current) < 0) {
                return Outcome{State::UpToDate,
                               std::format("The newest stable release, {}, is older than this build, {}. It updates once a stable release is newer.",
                                           newest_tag, LauncherVersion()),
                               std::nullopt};
            }
            return Outcome{State::UpToDate, "This is the newest version, " + LauncherVersion() + ".", std::nullopt};
        }
        Release release;
        release.tag = Text(*chosen, "tag_name");
        release.name = Text(*chosen, "name");
        release.notes = Text(*chosen, "body");
        release.page = Text(*chosen, "html_url");
        if (release.name.empty()) {
            release.name = release.tag;
        }
        const nlohmann::json *asset = assetOf(*chosen);
        release.asset_name = Text(*asset, "name");
        release.asset_url = Text(*asset, "browser_download_url");
        if (const auto size = asset->find("size"); size != asset->end() && size->is_number_unsigned()) {
            release.asset_size = size->get<std::uint64_t>();
        }
        // Its digest is the whole point: a file GitHub gives none for isn't installed.
        const std::string digest = Lower(Text(*asset, "digest"));
        if (!digest.starts_with("sha256:") || digest.size() != 7 + 64 || !IsHex(std::string_view(digest).substr(7))) {
            return Outcome{State::Failed,
                           std::format("Version {}'s file, {}, comes with no SHA-256 from GitHub to check it by, so it won't be installed.", release.tag,
                                       release.asset_name),
                           std::move(release)};
        }
        release.sha256 = digest.substr(7);
        // Its name becomes a file's in the update folder: one plain name.
        if (SafeName(release.asset_name) != release.asset_name || release.asset_name.find('/') != std::string::npos ||
            release.asset_url.empty()) {
            return Outcome{State::Failed, std::format("Version {}'s file can't be downloaded: its name or address isn't one.", release.tag),
                           std::move(release)};
        }
        return Outcome{State::Available, {}, std::move(release)};
    });
}

void Updater::Download() {
    if (busy() || release_.asset_url.empty() || release_.sha256.empty() || (state_ != State::Available && state_ != State::Failed)) {
        return;
    }
    Run(State::Downloading, [this, release = release_, work = folder_ / kWorkFolder] {
        const fs::path file = Under(work, release.asset_name);
        fs::path       part = file;
        part += ".part";
        std::error_code error;
        fs::create_directories(work, error);
        fs::remove(file, error);
        fs::remove(part, error);
        const auto failed = [&](std::string why) {
            std::error_code ignored;
            fs::remove(part, ignored);
            return Outcome{State::Failed, std::move(why), std::nullopt};
        };
        total_ = release.asset_size;
        const http::Progress progress = [this, &release](std::uint64_t done, std::uint64_t total) {
            done_ = done;
            total_ = total > 0 ? total : release.asset_size;
            return !worker_stop_;
        };
        std::string why;
        if (!http::Download(MakeRequest(release.asset_url, "application/octet-stream"), part, progress, why)) {
            if (worker_stop_) {
                fs::remove(part, error);
                return Outcome{State::Available, "The download was stopped.", std::nullopt};
            }
            return failed("The download didn't finish: " + why + ".");
        }
        const std::uint64_t size = fs::file_size(part, error);
        if (error) {
            return failed("The download can't be read back to check it: " + error.message() + ".");
        }
        if (release.asset_size != 0 && size != release.asset_size) {
            return failed(std::format("The download is {} bytes where GitHub says {}, so it was deleted. Try again.", size, release.asset_size));
        }
        // Checked as it lies on the disk, which is what's installed.
        convert::Sha256Stream     digest;
        std::ifstream             stream(part, std::ios::binary);
        std::vector<unsigned char> buffer(std::size_t{1} << 20);
        while (stream) {
            stream.read(reinterpret_cast<char *>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
            digest.Add(std::span(buffer).first(static_cast<std::size_t>(stream.gcount())));
            if (worker_stop_) {
                stream.close();
                fs::remove(part, error);
                return Outcome{State::Available, "The download was stopped.", std::nullopt};
            }
        }
        if (!stream.eof()) {
            stream.close();
            return failed("The download can't be read back to check it.");
        }
        stream.close();
        const std::string found = convert::HexOf(digest.Finish());
        if (found != release.sha256) {
            return failed(std::format("The download doesn't match the SHA-256 GitHub gives for it (it's {}, not {}), so it was deleted. Try again; if "
                                      "it happens again, the release itself is wrong.",
                                      found, release.sha256));
        }
        fs::rename(part, file, error);
        if (error) {
            return failed("The download can't be kept: " + error.message() + ".");
        }
        return Outcome{State::Ready, std::format("Downloaded {} and checked it.", release.asset_name), std::nullopt};
    });
}

void Updater::Install() {
    if (state_ != State::Ready) {
        return;
    }
    Run(State::Installing, [this, release = release_, folder = folder_] {
        const fs::path  work = folder / kWorkFolder;
        const fs::path  zip_path = Under(work, release.asset_name);
        const fs::path  staging = work / kStaging;
        std::error_code error;
        std::ifstream   zip(zip_path, std::ios::binary);
        if (!zip) {
            return Outcome{State::Failed, "The downloaded update is gone: download it again.", std::nullopt};
        }
        // Everything is looked at before anything is written: an archive with one bad name isn't installed at all.
        std::vector<ZipEntry> entries;
        try {
            entries = ReadZipIndex(zip);
        } catch (const convert::Failure &failure) {
            return Outcome{State::Failed, std::string("The update can't be read: ") + failure.what() + ".", std::nullopt};
        }
        const auto refused = [](std::string why) { return Outcome{State::Failed, std::move(why) + ", so it won't be installed.", std::nullopt}; };
        std::uint64_t         total = 0;
        std::set<std::string> in_zip;
        const ZipEntry       *manifest_entry = nullptr;
        for (const ZipEntry &entry : entries) {
            if (entry.name.empty() && !(entry.folder && (entry.stored == "./" || entry.stored == ".\\"))) {
                return refused("The update holds a name that could reach outside the game's folder (" + entry.stored + ")");
            }
            if (entry.link) {
                return refused("The update holds a link (" + entry.stored + "), which a release never does");
            }
            if (entry.folder) {
                continue; // folders are made for the files in them; an empty data/ in a release is the player's to fill
            }
            if (Players(TopOf(entry.name))) {
                return refused("The update holds " + entry.name + ", where the player's own files are");
            }
            if (!in_zip.insert(entry.name).second) {
                return refused("The update holds " + entry.name + " twice");
            }
            if (entry.name == kManifest) {
                manifest_entry = &entry;
            }
            total += entry.size;
        }
        // Its manifest names exactly the files it holds, the launcher among them.
        if (manifest_entry == nullptr) {
            return refused("The update has no release.json");
        }
        std::optional<Manifest> fresh;
        try {
            const convert::Bytes text = ReadZipEntry(zip, *manifest_entry);
            std::string          why;
            fresh = ParseManifest(std::string_view(reinterpret_cast<const char *>(text.data()), text.size()), why);
            if (!fresh) {
                return refused("The update's release.json can't be used: " + why);
            }
        } catch (const convert::Failure &failure) {
            return refused(std::string("The update's release.json can't be read: ") + failure.what());
        }
        in_zip.erase(kManifest);
        if (std::set<std::string>(fresh->files.begin(), fresh->files.end()) != in_zip) {
            return refused("The update's release.json doesn't list the files it holds");
        }
        const std::string launcher_name = std::string("noktus-launcher") + kExecutableSuffix;
        if (!in_zip.contains(launcher_name)) {
            return refused("The update isn't laid out as a release: it has no " + launcher_name + " at its top");
        }
        const std::optional<Manifest> old = ReadManifest(folder);
        if (!old) {
            return Outcome{State::Failed, "This folder wasn't made by a release: it has no release.json, so nothing in it is replaced.", std::nullopt};
        }
        // An earlier install's list not yet settled: what it needs is still set aside, and the next start puts it right first.
        if (Exists(work / kSwapping)) {
            return Outcome{State::Failed, "An earlier install didn't finish: start the launcher again to put it right, then install.", std::nullopt};
        }
        const fs::space_info room = fs::space(folder, error);
        if (!error && room.available < total + (std::uint64_t{64} << 20)) {
            return Outcome{State::Failed, std::format("There isn't room to install the update: it needs {} and {} is free.", Size(total), Size(room.available)),
                           std::nullopt};
        }
        // Each file goes where a file can: not where a folder is, nor under something that isn't a folder.
        const auto blocked = [&](const std::string &name) {
            std::error_code look;
            if (fs::is_directory(fs::symlink_status(Under(folder, name), look))) {
                return true;
            }
            for (const std::string &above : FoldersAbove(name)) {
                const fs::file_status status = fs::symlink_status(Under(folder, above), look);
                if (status.type() != fs::file_type::not_found && status.type() != fs::file_type::directory) {
                    return true;
                }
            }
            return false;
        };
        // A file already where a new one goes, which the old release didn't have, is the player's: never moved, never deleted.
        std::set<std::string> had;
        for (const std::string &name : old->files) {
            had.insert(Lower(name));
        }
        for (const std::string &name : fresh->files) {
            if (blocked(name)) {
                return Outcome{State::Failed, "The update can't be put in place: something of another kind is where " + name + " goes.", std::nullopt};
            }
            if (!had.contains(Lower(name)) && Exists(Under(folder, name))) {
                return Outcome{State::Failed, name + " is yours, not the release's: move it elsewhere, then install.", std::nullopt};
            }
        }

        // Unpacked beside the release first, on the same disk, so that putting it in place is only renames.
        fs::remove_all(staging, error);
        if (error) {
            return Outcome{State::Failed, "Can't empty " + ToUtf8(staging) + ": " + error.message() + ".", std::nullopt};
        }
        total_ = total;
        std::uint64_t done = 0;
        for (const ZipEntry &entry : entries) {
            if (entry.folder) {
                continue;
            }
            if (worker_stop_) {
                fs::remove_all(staging, error);
                return Outcome{State::Ready, "The install was stopped before anything was replaced.", std::nullopt};
            }
            try {
                const fs::path       into = Under(staging, entry.name);
                const convert::Bytes bytes = ReadZipEntry(zip, entry);
                fs::create_directories(into.parent_path());
                std::ofstream out(into, std::ios::binary | std::ios::trunc);
                out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                out.close();
                if (!out) {
                    convert::Fail("can't write {}", ToUtf8(into));
                }
#ifndef _WIN32
                // What ran before runs after, whatever the archive's maker recorded.
                const std::string lower = Lower(entry.name);
                if (entry.executable || lower == "noktus-launcher" || lower == "darkcloud") {
                    fs::permissions(into, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec, fs::perm_options::add);
                }
#endif
            } catch (const std::exception &failure) {
                fs::remove_all(staging, error);
                return Outcome{State::Failed, std::string("The update can't be unpacked: ") + failure.what() + ".", std::nullopt};
            }
            done += entry.size;
            done_ = done;
        }
        zip.close(); // Windows can't delete it while it's open

        // File by file: each of the new release's moves the old one, if there is one, aside and comes in; each of the old release's the new
        // one hasn't goes aside; release.json comes in last, so that the folder only says it's the new release once it is. Nothing either
        // manifest doesn't name is moved. A running program's file can be renamed, even on Windows, but not deleted there: the old files go
        // into a folder of their own, deleted once nothing runs from them. If anything can't move, all of it goes back.
        std::vector<std::string> incoming = fresh->files;
        incoming.emplace_back(kManifest);
        std::vector<std::string> leaving;
        {
            std::set<std::string> kept;
            for (const std::string &name : fresh->files) {
                kept.insert(Lower(name));
            }
            for (const std::string &name : old->files) {
                if (!kept.contains(Lower(name)) && Exists(Under(folder, name))) {
                    leaving.push_back(name);
                }
            }
        }
        const std::string asides_name = kAsides + std::format("{:020}", SDL_GetTicks());
        const fs::path    asides = work / asides_name;
        // Before anything moves, what will: if the launcher is killed or the power goes part way, the next start puts it all back. "o": an old
        // file goes aside, and a new one may come in; "n": a new file where there was none.
        const fs::path marker = work / kSwapping;
        {
            std::ofstream list(marker, std::ios::binary | std::ios::trunc);
            list << asides_name << '\n';
            for (const std::string &name : incoming) {
                list << (Exists(Under(folder, name)) ? "o " : "n ") << name << '\n';
            }
            for (const std::string &name : leaving) {
                list << "o " << name << '\n';
            }
            list.close();
            if (!list) {
                fs::remove(marker, error);
                fs::remove_all(staging, error);
                return Outcome{State::Failed, "The update can't be put in place: can't write " + ToUtf8(marker) + ". Nothing was changed.", std::nullopt};
            }
        }
        std::vector<std::string> moved;  // set aside
        std::vector<std::string> placed; // the new one in
        std::string              failure;
        for (const std::string &name : incoming) {
            const fs::path place = Under(folder, name);
            if (Exists(place)) {
                Patiently([&](std::error_code &step) { MoveFile(place, Under(asides, name), step); }, error);
                if (error) {
                    failure = std::format("{} can't be moved aside ({}). If the game is running, close it", name, error.message());
                    break;
                }
                moved.push_back(name);
            }
            Patiently([&](std::error_code &step) { MoveFile(Under(staging, name), place, step); }, error);
            if (error) {
                failure = std::format("the new {} can't be moved in ({})", name, error.message());
                break;
            }
            placed.push_back(name);
        }
        for (const std::string &name : failure.empty() ? leaving : std::vector<std::string>{}) {
            Patiently([&](std::error_code &step) { MoveFile(Under(folder, name), Under(asides, name), step); }, error);
            if (error) {
                failure = std::format("{} can't be moved aside ({}). If the game is running, close it", name, error.message());
                break;
            }
            moved.push_back(name);
        }
        if (!failure.empty()) {
            bool back = true;
            for (const std::string &name : placed) {
                Patiently([&](std::error_code &step) { MoveFile(Under(folder, name), Under(staging, name), step); }, error);
                back = back && !error;
            }
            for (const std::string &name : moved) {
                if (Exists(Under(folder, name))) {
                    back = false; // its new one is still there
                    continue;
                }
                Patiently([&](std::error_code &step) { MoveFile(Under(asides, name), Under(folder, name), step); }, error);
                back = back && !error;
            }
            // While anything isn't back, the list stays for the next start to finish with.
            if (back) {
                for (const std::string &name : placed) {
                    RemoveIfEmpty(folder, name); // folders made for new files
                }
                fs::remove(marker, error);
                fs::remove_all(staging, error);
                fs::remove_all(asides, error);
            }
            return Outcome{State::Failed,
                           "The update can't be put in place: " + failure + "." +
                               (back ? " Everything is as it was." : " Not everything could be put back yet: starting the launcher again in a minute does it."),
                           std::nullopt};
        }
        // The list goes first: without it, the install is whole. If it can't go, emptied it names nothing to put back.
        Patiently([&](std::error_code &step) { fs::remove(marker, step); }, error);
        if (error) {
            std::ofstream(marker, std::ios::binary | std::ios::trunc);
        }
        // Then what can go goes: folders the old release's files left empty, and the old files but what's running, for a later start.
        for (const std::string &name : leaving) {
            RemoveIfEmpty(folder, name);
        }
        fs::remove_all(staging, error);
        fs::remove_all(asides, error);
        fs::remove(zip_path, error);
        fs::remove(work, error); // only if it's empty now
        return Outcome{State::Done, std::format("Version {} is installed.", release.tag), std::nullopt};
    });
}

void TidyAfterUpdate(const fs::path &folder) {
    const fs::path  work = folder / kWorkFolder;
    const fs::path  marker = work / kSwapping;
    const fs::path  dropped = work / kDropped;
    const fs::path  staging = work / kStaging;
    std::error_code error;
    // Only in a release's folder, and only if an install was ever under way in it: a folder of other things is never touched.
    if (!fs::is_directory(work, error) || (!ReadManifest(folder) && !Exists(marker))) {
        return;
    }
    const auto age = [&](const fs::path &path) {
        std::error_code unknown;
        const auto      touched = fs::last_write_time(path, unknown);
        return unknown ? fs::file_time_type::duration::max() : fs::file_time_type::clock::now() - touched;
    };
    // An install stopped part way, killed or by the power going, left its list of what it was moving: each old file goes back from where it
    // was set aside, and each new file that came in where there was none goes out, so the folder is the old release again, exactly. A new
    // file, which may be this very launcher, can't be deleted while it runs on Windows but can be renamed: it goes into the update folder,
    // deleted at a later start. A list written in the last minute may be another launcher's install under way, and is left alone, with
    // everything else, until a later start.
    if (Exists(marker)) {
        if (age(marker) < std::chrono::minutes(1)) {
            return;
        }
        std::string                                       asides_name;
        std::vector<std::pair<char, std::string>>         listed;
        {
            std::ifstream list(marker, std::ios::binary);
            std::getline(list, asides_name);
            for (std::string line; std::getline(list, line);) {
                const std::string name = line.size() > 2 ? line.substr(2) : std::string();
                if ((line.starts_with("o ") || line.starts_with("n ")) && SafeName(name) == name && !Players(TopOf(name))) {
                    listed.emplace_back(line[0], name);
                }
            }
        }
        const bool named = asides_name.starts_with(kAsides) && SafeName(asides_name) == asides_name && asides_name.find('/') == std::string::npos;
        const fs::path asides = work / FromUtf8(named ? asides_name : std::string(kAsides));
        for (int attempt = 0; attempt < 10 && !listed.empty(); attempt++) {
            if (attempt > 0) {
                SDL_Delay(100);
            }
            std::erase_if(listed, [&](const std::pair<char, std::string> &item) {
                const auto &[kind, name] = item;
                const fs::path place = Under(folder, name);
                std::error_code step;
                if (kind == 'n') {
                    // Came in only if it's no longer waiting in the unpacked copy.
                    if (Exists(place) && !Exists(Under(staging, name))) {
                        fs::remove_all(Under(dropped, name), step);
                        step.clear();
                        MoveFile(place, Under(dropped, name), step);
                        if (!step) {
                            RemoveIfEmpty(folder, name);
                        }
                    }
                    return !step;
                }
                if (!Exists(Under(asides, name))) {
                    return true; // never moved
                }
                if (Exists(place)) {
                    fs::remove_all(Under(dropped, name), step);
                    step.clear();
                    MoveFile(place, Under(dropped, name), step);
                    if (step) {
                        return false;
                    }
                }
                MoveFile(Under(asides, name), place, step);
                return !step;
            });
        }
        if (!listed.empty()) {
            return; // the next start tries again
        }
        fs::remove(marker, error);
        if (error) {
            return;
        }
    }
    // What the update folder holds, only what an update makes there: old files and dropped ones go once nothing runs from them; an unpacked
    // copy or a download only once it's old enough not to be another launcher's, still at work.
    std::vector<fs::path> left;
    for (fs::directory_iterator it(work, error), end; !error && it != end; it.increment(error)) {
        left.push_back(it->path());
    }
    for (const fs::path &path : left) {
        const std::string name = ToUtf8(path.filename());
        const bool        download = name.ends_with(PlatformSuffix()) || (name.ends_with(".part") && name.substr(0, name.size() - 5).ends_with(PlatformSuffix()));
        if (name == kDropped || name.starts_with(kAsides) || (name == kStaging && age(path) >= std::chrono::minutes(5)) ||
            (download && age(path) >= std::chrono::hours(1))) {
            fs::remove_all(path, error);
        }
    }
    fs::remove(work, error); // only if it's empty now
}

bool RestartLauncher(const fs::path &launcher, std::string &error) {
    const std::string path = ToUtf8(launcher);
    const char       *args[] = {path.c_str(), nullptr};
    SDL_Process      *process = SDL_CreateProcess(args, false);
    if (process == nullptr) {
        error = std::string("Can't start the launcher again: ") + SDL_GetError();
        return false;
    }
    SDL_DestroyProcess(process); // it carries on once this one has gone
    return true;
}

// --write-release-manifest <folder> <version> <top>...: release.json for a release folder just made, naming every regular file at or under
// the given top-level items, and nothing else: a folder the game has been played from also holds the player's log, shortcuts and the like.
int WriteReleaseManifest(const fs::path &folder, const std::string &version, const std::vector<std::string> &tops) {
    const auto fail = [](const std::string &why) {
        std::fprintf(stderr, "release manifest: %s\n", why.c_str());
        return 1;
    };
    if (!ParseVersion(version)) {
        return fail(version + " isn't a version (1.2.3, or 1.2.3-beta.1)");
    }
    std::set<std::string>    named;
    std::vector<std::string> files;
    for (const std::string &top : tops) {
        if (SafeName(top) != top || top.find('/') != std::string::npos || Players(top) || Lower(top) == kManifest) {
            return fail(top + " can't be one of a release's own top-level items");
        }
        if (!named.insert(Lower(top)).second) {
            continue;
        }
        std::error_code       error;
        const fs::path        place = Under(folder, top);
        const fs::file_status status = fs::symlink_status(place, error);
        if (fs::is_regular_file(status)) {
            files.push_back(top);
            continue;
        }
        if (!fs::is_directory(status)) {
            return fail(top + (status.type() == fs::file_type::not_found ? " isn't in " + ToUtf8(folder) : " is neither a file nor a folder"));
        }
        for (fs::recursive_directory_iterator it(place, error), end; !error && it != end; it.increment(error)) {
            std::string name = top + "/" + ToUtf8(it->path().lexically_relative(place));
            std::ranges::replace(name, '\\', '/');
            const fs::file_status entry = it->symlink_status(error);
            if (fs::is_symlink(entry)) {
                return fail(name + " is a link, which a release can't hold");
            }
            if (!fs::is_regular_file(entry)) {
                continue;
            }
            if (SafeName(name) != name) {
                return fail(name + " isn't a name a release can hold");
            }
            files.push_back(name);
        }
        if (error) {
            return fail("can't read " + ToUtf8(place) + ": " + error.message());
        }
    }
    std::ranges::sort(files);
    // Either system's: a Windows release's manifest may be written on Linux.
    if (!std::ranges::contains(files, std::string("noktus-launcher.exe")) && !std::ranges::contains(files, std::string("noktus-launcher"))) {
        return fail("the items named hold no noktus-launcher at the release's top");
    }
    const nlohmann::json document = {{"schema_version", 1}, {"kind", "release"}, {"version", version}, {"files", files}};
    std::ofstream        stream(folder / kManifest, std::ios::binary | std::ios::trunc);
    stream << document.dump(2) << '\n';
    stream.close();
    if (!stream) {
        return fail("can't write " + ToUtf8(folder / kManifest));
    }
    std::printf("release manifest: %zu files, version %s, in %s\n", files.size(), version.c_str(), ToUtf8(folder / kManifest).c_str());
    return 0;
}

std::optional<int> UpdateFromConsole(int argc, char **argv) {
    if (argc >= 2 && std::string_view(argv[1]) == "--write-release-manifest") {
        if (argc < 5) {
            std::fprintf(stderr, "usage: noktus-launcher --write-release-manifest <folder> <version> <top-level item>...\n");
            return 1;
        }
        return WriteReleaseManifest(FromUtf8(argv[2]), argv[3], std::vector<std::string>(argv + 4, argv + argc));
    }
    if (argc < 2) {
        return std::nullopt;
    }
    const std::string_view command = argv[1];
    const bool             install = command == "--update";
    if (!install && command != "--check-update") {
        return std::nullopt;
    }
    Channel channel = DefaultChannel();
    if (argc != 2) {
        const std::optional<Channel> asked = argc == 4 && std::string_view(argv[2]) == "--channel" ? ParseChannel(argv[3]) : std::nullopt;
        if (!asked) {
            std::fprintf(stderr, "usage: noktus-launcher %s [--channel stable|nightly]\n", argv[1]);
            return 1;
        }
        channel = *asked;
    }
    Updater updater(LauncherFolder());
    if (updater.state() == Updater::State::Unsupported) {
        std::printf("update: not for this build: %s\n", updater.why_unsupported().c_str());
        return 2;
    }
    const auto wait = [&updater] {
        int shown = -1;
        while (updater.busy()) {
            SDL_Delay(100);
            updater.Poll();
            const int tenths = static_cast<int>(updater.progress() * 10.0f);
            if (updater.busy() && updater.state() != Updater::State::Checking && tenths != shown) {
                shown = tenths;
                std::printf("  %d%%\n", tenths * 10);
                std::fflush(stdout);
            }
        }
        if (updater.state() == Updater::State::Failed) {
            std::fflush(stdout);
            std::fprintf(stderr, "update: %s\n", updater.failure().c_str());
            return false;
        }
        return true;
    };
    std::printf("update: this is version %s; looking for a newer one on %s\n", LauncherVersion().c_str(), ChannelName(channel));
    updater.Check(channel);
    if (!wait()) {
        return 1;
    }
    if (updater.state() == Updater::State::UpToDate) {
        std::printf("update: up to date: %s\n", updater.note().c_str());
        return 0;
    }
    const Release &release = updater.release();
    std::printf("update: version %s is out: %s\n  %s, %s\n  %s\n", release.tag.c_str(), release.name.c_str(), release.asset_name.c_str(),
                Size(release.asset_size).c_str(), release.page.c_str());
    if (!release.notes.empty()) {
        std::printf("\n%s\n\n", release.notes.c_str());
    }
    if (!install) {
        return 3;
    }
    std::printf("update: downloading %s\n", release.asset_name.c_str());
    updater.Download();
    if (!wait()) {
        return 1;
    }
    if (updater.state() != Updater::State::Ready) {
        std::fflush(stdout);
        std::fprintf(stderr, "update: %s\n", updater.note().c_str());
        return 1;
    }
    std::printf("update: %s\nupdate: installing\n", updater.note().c_str());
    updater.Install();
    if (!wait()) {
        return 1;
    }
    std::printf("update: %s\n", updater.note().c_str());
    return updater.state() == Updater::State::Done ? 0 : 1;
}

} // namespace noktus::launcher
