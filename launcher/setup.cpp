#include "setup.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <format>
#include <fstream>
#include <iterator>
#include <system_error>

#include "disc.hpp"
#include "gameplay.hpp"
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
constexpr std::array<float, Setup::kStages> kShare = {0.03f, 0.30f, 0.62f, 0.01f, 0.02f, 0.02f};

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
    if (!fs::exists(places.converter, found)) {
        error = "dcdata, which converts what Noktus's converter doesn't yet, isn't beside the launcher: " + ToUtf8(places.converter);
        return false;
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
    pending_.clear();
    failure_.clear();

    // Textures are only good whole, and the conversion stops on a part-written one from an earlier try; the files copied off the disc are
    // kept, as the next try carries on from them.
    Clear(false);
    for (const fs::path &folder : {Scratch(places.data), Unfinished(places.data)}) {
        std::error_code made;
        fs::create_directories(folder, made);
        if (made) {
            error = "Can't make " + ToUtf8(folder) + ": " + made.message();
            return false;
        }
    }
    state_ = State::Running;
    Begin(1);
    return true;
}

void Setup::Begin(int stage) {
    stage_ = stage;
    doing_ = kDoing[stage - 1];
    copied_ = 0; // a stage of dcdata's says nothing of how far it's got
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
            RunOnWorker([target](const convert::Report &report) { convert::PublishTextures(target, report); });
            break;
        case 3:
            // dcdata's, until the converter takes the models over too.
            StartTool({"bake-models", ToUtf8(target), ToUtf8(target)});
            break;
        case 4:
            // The game's own documents, shipped beside it.
            RunOnWorker([shipped = places_.folder / "assets" / "gameplay", target](const convert::Report &report) {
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

void Setup::StartTool(const std::vector<std::string> &arguments) {
    const std::string         tool = ToUtf8(places_.converter);
    const std::string         scratch = ToUtf8(Scratch(places_.data));
    std::vector<const char *> args = {tool.c_str()};
    for (const std::string &argument : arguments) {
        args.push_back(argument.c_str());
    }
    args.push_back(nullptr);
    // Its scratch files go beside the data: they're large, and a system's temporary folder may be small or on another disc.
    SDL_Environment *environment = SDL_CreateEnvironment(true);
    if (environment != nullptr) {
        for (const char *name : {"TMPDIR", "TMP", "TEMP"}) {
            SDL_SetEnvironmentVariable(environment, name, scratch.c_str(), true);
        }
    }
    const SDL_PropertiesID properties = SDL_CreateProperties();
    SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, args.data());
    SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, environment);
    SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    process_ = SDL_CreateProcessWithProperties(properties);
    SDL_DestroyProperties(properties);
    SDL_DestroyEnvironment(environment);
    if (process_ == nullptr) {
        Fail(std::string("Can't start dcdata: ") + SDL_GetError());
    }
}

void Setup::ReadTool(bool last) {
    auto                  *output = SDL_GetProcessOutput(process_);
    std::array<char, 4096> bytes;
    while (output != nullptr) {
        const std::size_t got = SDL_ReadIO(output, bytes.data(), bytes.size());
        if (got == 0) {
            break;
        }
        pending_.append(bytes.data(), got);
    }
    for (std::size_t end; (end = pending_.find('\n')) != std::string::npos;) {
        Heard(pending_.substr(0, end));
        pending_.erase(0, end + 1);
    }
    if (last && !pending_.empty()) {
        Heard(std::move(pending_));
        pending_.clear();
    }
}

void Setup::Poll() {
    if (state_ != State::Running) {
        return;
    }
    if (worker_.joinable()) {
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
                Begin(stage_ + 1);
            }
        }
        return;
    }
    if (process_ == nullptr) {
        return;
    }
    ReadTool(false);
    int status = 0;
    if (SDL_WaitProcess(process_, false, &status)) {
        // What it said between the last read and stopping is still in the pipe, which goes with the process.
        ReadTool(true);
        SDL_DestroyProcess(process_);
        process_ = nullptr;
        if (status != 0) {
            Fail(std::format("dcdata stopped with status {} while {}. What it said is below.", status, kDoing[stage_ - 1]));
            return;
        }
        Begin(stage_ + 1);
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
    if (to_copy_ > 0) { // the converter's own stages say how far they've got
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
    if (process_ != nullptr) {
        SDL_KillProcess(process_, true);
        SDL_WaitProcess(process_, true, nullptr);
        SDL_DestroyProcess(process_);
        process_ = nullptr;
    }
    Clear(false);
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
    Clear(false);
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
    Clear(true);
    state_ = State::Done;
    doing_ = "Done";
}

void Setup::Clear(bool whole) {
    std::error_code ignored;
    fs::remove_all(Scratch(places_.data), ignored);
    if (!whole) {
        fs::remove_all(Unfinished(places_.data) / "textures", ignored);
        fs::remove(Unfinished(places_.data) / "models.json", ignored);
    }
}

} // namespace noktus::launcher
