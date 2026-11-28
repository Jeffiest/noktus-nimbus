#include "setup.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <format>
#include <set>
#include <fstream>
#include <iterator>
#include <system_error>

#include "disc.hpp"
#include "gameplay.hpp"
#include "models.hpp"
#include "sound.hpp"
#include "textures.hpp"
#include "raw.hpp"

namespace noktus::launcher {

namespace fs = std::filesystem;

namespace {

constexpr std::size_t kLinesKept = 400;

// Which disc an unfinished setup's files came from, by its index: the files are kept for the next try by their size alone, which another
// disc's could share.
constexpr const char *kDiscMark = ".setup-disc";

std::string DiscMark(const convert::Disc &disc) {
    const convert::Bytes index = convert::ReadExtent(disc.index);
    return std::format("{} {:016x}\n", index.size(), convert::Fnv1a(index));
}

// The stages an unfinished setup finished, one to a line after the build that did them, so the next setup from the same disc carries on
// after them rather than doing them again (the textures alone are minutes). A stage stopped part way isn't marked, and starts over. Another
// build's stages are all done again: a later stage relies on what an earlier one wrote, which another build may write differently.
constexpr const char *kStagesMark = ".setup-done";

// This build, by the launcher's executable, which holds the converter, and the shipped table it names the motions by. Empty if either
// can't be read, and then nothing is carried on from.
std::string BuildMark(const Places &places) {
    try {
        const convert::Bytes launcher = convert::ReadWhole(places.launcher);
        const convert::Bytes names = convert::ReadWhole(MotionNamesTable(places));
        return std::format("build {:016x} {:016x}", convert::Fnv1a(launcher), convert::Fnv1a(names));
    } catch (const std::exception &) {
        return {};
    }
}

std::set<int> FinishedStages(const fs::path &target, const std::string &build) {
    std::set<int> done;
    std::ifstream stream(target / kStagesMark);
    std::string   first;
    if (build.empty() || !std::getline(stream, first) || first != build) {
        return done;
    }
    for (int stage; stream >> stage;) {
        done.insert(stage);
    }
    return done;
}

void MarkFinished(const fs::path &target, const std::string &build, int stage) {
    if (build.empty()) {
        return;
    }
    std::set<int> done = FinishedStages(target, build);
    done.insert(stage);
    std::ofstream stream(target / kStagesMark, std::ios::trunc);
    stream << build << '\n';
    for (const int finished : done) {
        stream << finished << '\n';
    }
}

// An unfinished setup's files are kept only if they came from this disc: otherwise the folder starts again.
void KeepOnlySameDisc(const convert::Disc &disc, const fs::path &target) {
    const std::string mark = DiscMark(disc);
    std::string       found;
    {
        std::ifstream stream(target / kDiscMark, std::ios::binary);
        found.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
    }
    if (found != mark) {
        // Only once the folder is truly empty does the mark go in: a file another program held open would otherwise be kept as this disc's.
        std::error_code error;
        fs::remove_all(target, error);
        if (!error) {
            fs::create_directories(target, error);
        }
        if (error) {
            convert::Fail("can't empty {} of another disc's files: {}", ToUtf8(target), error.message());
        }
        std::ofstream(target / kDiscMark, std::ios::binary) << mark;
    }
}

// Each stage's share of a whole setup, as timed on the owner's desktop: the textures and models take nearly all of it.
constexpr std::array<float, Setup::kStages> kShare = {0.04f, 0.48f, 0.44f, 0.01f, 0.02f, 0.01f};

constexpr std::array<const char *, Setup::kStages> kDoing = {
    "Copying the disc's files",
    "Converting the textures",
    "Converting the models",
    "Writing the gameplay documents",
    "Converting the sound",
    "Putting the data in place",
};

} // namespace

Setup::~Setup() {
    Stop();
}

bool Setup::Start(const Places &places, const fs::path &disc, std::string &error) {
    if (state_ == State::Running) {
        error = "A setup is already running.";
        return false;
    }
    std::error_code found;
    // What the game ships for the setup, checked now rather than minutes in.
    for (const fs::path &shipped : {GameplayDocuments(places), MotionNamesTable(places)}) {
        if (!fs::exists(shipped, found)) {
            error = "The game's own files for the setup aren't beside the launcher: " + ToUtf8(shipped) + " is missing. Reinstall the game.";
            return false;
        }
    }
    // The game reads a data.zip beside the data's place before any data folder, so a folder set up beside one would never be used.
    if (fs::is_regular_file(places.data.parent_path() / "data.zip", found)) {
        error = "There's a data.zip beside the data's place, which the game reads before any data folder: move it away or delete it, then set up "
                "again. It's at " + ToUtf8(places.data.parent_path() / "data.zip") + ".";
        return false;
    }
    places_ = places;
    disc_ = disc;
    said_.clear();
    heard_ = 0;
    failure_.clear();

    build_ = BuildMark(places);
    // What an earlier setup made is kept: the next carries on from the stages it finished. Launchers before 2026-11-28 kept dcdata's
    // scratch files beside it, which a stopped one could leave behind.
    {
        fs::path scratch = places.data;
        scratch += ".partial.stage";
        std::error_code ignored;
        fs::remove_all(scratch, ignored);
    }
    std::error_code made;
    fs::create_directories(Unfinished(places.data), made);
    if (made) {
        error = "Can't make " + ToUtf8(Unfinished(places.data)) + ": " + made.message();
        return false;
    }
    state_ = State::Running;
    Begin(1);
    return true;
}

// The stage after this one that an earlier setup from the same disc hasn't already finished. The disc's files are always checked first, as
// that's where another disc's folder is emptied.
void Setup::Advance() {
    const fs::path target = Unfinished(places_.data);
    MarkFinished(target, build_, stage_);
    const std::set<int> done = FinishedStages(target, build_);
    int                 next = stage_ + 1;
    // The gameplay documents are always written again: they take no time, and the game's own may have changed with the same launcher.
    while (next < kStages && next != 4 && done.contains(next)) {
        Heard(std::format("{}: already done", kDoing[next - 1]));
        next++;
    }
    Begin(next);
}

void Setup::Begin(int stage) {
    stage_ = stage;
    doing_ = kDoing[stage - 1];
    copied_ = 0;
    to_copy_ = 0;
    const fs::path target = Unfinished(places_.data);
    switch (stage) {
        case 1:
            // The disc's files, and with them the bar moving with the bytes.
            RunOnWorker([disc = disc_, target](const convert::Report &report) {
                const convert::Disc opened = convert::OpenDisc(disc);
                KeepOnlySameDisc(opened, target);
                const convert::RawSummary summary = convert::ExtractRaw(opened, target, report);
                report.say(std::format("release: {}", summary.release));
                report.say(std::format("{} files: {} copied, {} already there", summary.files, summary.written, summary.kept));
            });
            break;
        case 2:
            RunOnWorker([target](const convert::Report &report) {
                // A stopped texture stage's pictures are only part of them, and the stage writes every one again.
                std::error_code error;
                fs::remove_all(target / "textures", error);
                convert::PublishTextures(target, report);
            });
            break;
        case 3:
            RunOnWorker([names = MotionNamesTable(places_), target](const convert::Report &report) {
                convert::PublishModels(target, report, 0, names);
            });
            break;
        case 4:
            // The game's own documents, shipped beside it.
            RunOnWorker([shipped = GameplayDocuments(places_), target](const convert::Report &report) {
                convert::PublishGameplay(shipped, target, report);
            });
            break;
        case 5:
            RunOnWorker([target](const convert::Report &report) { convert::PublishSound(target, report); });
            break;
        default:
            PutInPlace();
            break;
    }
}

// Noktus's converter's stages run on a thread of their own, so the window keeps answering; what they say and how far they've got come back
// through the lock and the atomics, which Poll reads.
void Setup::RunOnWorker(std::function<void(const convert::Report &)> work) {
    worker_done_ = false;
    worker_stop_ = false;
    copied_ = 0;
    to_copy_ = 0;
    worker_failure_.clear();
    worker_said_.clear(); // a stopped setup's, never handed over
    worker_ = std::jthread([this, work = std::move(work)] {
        try {
            convert::Report report;
            report.say = [this](std::string_view line) {
                std::lock_guard lock(worker_lock_);
                worker_said_.emplace_back(line);
            };
            report.progress = [this](const convert::RawProgress &now) {
                copied_ = now.bytes;
                to_copy_ = now.total_bytes;
                return !worker_stop_;
            };
            work(report);
        } catch (const std::exception &error) {
            std::lock_guard lock(worker_lock_);
            worker_failure_ = error.what();
        }
        worker_done_ = true;
    });
}

void Setup::Poll() {
    if (state_ != State::Running || !worker_.joinable()) {
        return;
    }
    // Whether it has finished is read first: what it said and why it failed are set before it says so, and all of it is taken below.
    const bool               finished = worker_done_;
    std::vector<std::string> lines;
    std::string              failure;
    {
        std::lock_guard lock(worker_lock_);
        lines.swap(worker_said_);
        failure = worker_failure_;
    }
    for (std::string &line : lines) {
        Heard(std::move(line));
    }
    if (finished) {
        worker_.join();
        if (!failure.empty()) {
            Fail(std::format("{} stopped: {}", kDoing[stage_ - 1], failure));
        } else {
            Advance();
        }
    }
}

float Setup::done() const {
    if (state_ == State::Done) {
        return 1.0f;
    }
    if (stage_ < 1) {
        return 0.0f;
    }
    float share = 0.0f;
    for (int i = 0; i < stage_ - 1; i++) {
        share += kShare[i];
    }
    if (to_copy_ > 0) { // the stages that can tell say how far they've got
        share += kShare[stage_ - 1] * static_cast<float>(copied_) / static_cast<float>(to_copy_);
    }
    return share;
}

void Setup::Stop() {
    if (state_ != State::Running) {
        return;
    }
    if (worker_.joinable()) {
        worker_stop_ = true;
        worker_.join();
    }
    state_ = State::Stopped;
    doing_ = "Stopped";
}

void Setup::Heard(std::string line) {
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    said_.push_back(std::move(line));
    heard_++;
    if (said_.size() > kLinesKept) {
        said_.erase(said_.begin(), said_.begin() + static_cast<std::ptrdiff_t>(said_.size() - kLinesKept));
    }
}

void Setup::Fail(std::string why) {
    state_ = State::Failed;
    failure_ = std::move(why);
}

// The old data is moved aside, the new moved in, and only then is the old deleted: if the new can't go in, the old goes back. The aside's
// name is one no player would give a folder of their own.
void Setup::PutInPlace() {
    std::error_code error;
    const fs::path  data = places_.data;
    fs::path        aside;
    if (fs::exists(data, error)) {
        aside = data;
        aside += ".replaced-by-setup-" + std::to_string(SDL_GetTicks());
        fs::rename(data, aside, error);
        if (error) {
            state_ = State::Failed;
            failure_ = "Can't move the old data aside: " + error.message() + ". The new data is in " + ToUtf8(Unfinished(data)) +
                       ", and the old data is where it was.";
            return;
        }
    }
    fs::rename(Unfinished(data), data, error);
    if (error) {
        std::error_code back;
        if (!aside.empty()) {
            fs::rename(aside, data, back);
        }
        state_ = State::Failed;
        failure_ = "Can't move the data into place: " + error.message() + ". The new data is in " + ToUtf8(Unfinished(data)) +
                   (aside.empty() ? std::string(".") : back ? ", and the old data is in " + ToUtf8(aside) + "." : ", and the old data is back where it was.");
        return;
    }
    if (!aside.empty()) {
        fs::remove_all(aside, error);
    }
    fs::remove(data / kDiscMark, error);
    fs::remove(data / kStagesMark, error);
    state_ = State::Done;
    doing_ = "Done";
}

} // namespace noktus::launcher
