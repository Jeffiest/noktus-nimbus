#include "setup.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <system_error>

namespace noktus::launcher {

namespace fs = std::filesystem;

namespace {

constexpr std::size_t kLinesKept = 400;

// dcdata says a line as each stage ends: the next stage, and what it's doing, starts there.
struct Milestone {
    std::string_view heard;
    int              next;
    const char      *doing;
};

constexpr std::array kMilestones = {
    Milestone{"verified ", 2, "Converting the textures and models"},
    Milestone{"published ", 3, "Writing the gameplay documents"}, // the models, the last of the conversion
    Milestone{"published ", 4, "Converting the sound"},           // the gameplay documents
    Milestone{"published ", 5, "Putting the data in place"},      // the sound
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
        error = "The converter isn't beside the launcher: " + ToUtf8(places.converter);
        return false;
    }
    // The game reads a data.zip beside the data's place before any data folder, so a folder set up beside one would never be used.
    if (fs::is_regular_file(places.data.parent_path() / "data.zip", found)) {
        error = "There's a data.zip beside the data's place, which the game reads before any data folder: move it away or delete it, then set up "
                "again. It's at " + ToUtf8(places.data.parent_path() / "data.zip") + ".";
        return false;
    }
    places_ = places;
    said_.clear();
    heard_ = 0;
    pending_.clear();
    failure_.clear();

    // Textures are only good whole, and the converter stops on a part-written one from an earlier try; the files copied off the disc are
    // kept, as it carries on from them.
    Clear(false);
    for (const fs::path &folder : {Scratch(places.data), Unfinished(places.data)}) {
        std::error_code made;
        fs::create_directories(folder, made);
        if (made) {
            error = "Can't make " + ToUtf8(folder) + ": " + made.message();
            return false;
        }
    }

    const std::string tool = ToUtf8(places.converter);
    const std::string source = ToUtf8(disc);
    const std::string target = ToUtf8(Unfinished(places.data));
    const std::string scratch = ToUtf8(Scratch(places.data));
    const char       *args[] = {tool.c_str(), "extract", source.c_str(), target.c_str(), nullptr};

    // Its scratch files go beside the data: they're large, and a system's temporary folder may be small or on another disc.
    SDL_Environment *environment = SDL_CreateEnvironment(true);
    if (environment != nullptr) {
        for (const char *name : {"TMPDIR", "TMP", "TEMP"}) {
            SDL_SetEnvironmentVariable(environment, name, scratch.c_str(), true);
        }
    }
    const SDL_PropertiesID properties = SDL_CreateProperties();
    SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, args);
    SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, environment);
    SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    process_ = SDL_CreateProcessWithProperties(properties);
    SDL_DestroyProperties(properties);
    SDL_DestroyEnvironment(environment);
    if (process_ == nullptr) {
        error = std::string("Can't start the converter: ") + SDL_GetError();
        return false;
    }
    state_ = State::Running;
    stage_ = 1;
    doing_ = "Copying the disc's files";
    return true;
}

void Setup::Poll() {
    if (process_ == nullptr) {
        return;
    }
    auto                   *output = SDL_GetProcessOutput(process_);
    std::array<char, 4096> bytes;
    while (output != nullptr) {
        const std::size_t got = SDL_ReadIO(output, bytes.data(), bytes.size());
        if (got == 0) {
            break;
        }
        pending_.append(bytes.data(), got);
        for (std::size_t end; (end = pending_.find('\n')) != std::string::npos;) {
            Heard(pending_.substr(0, end));
            pending_.erase(0, end + 1);
        }
    }
    int status = 0;
    if (SDL_WaitProcess(process_, false, &status)) {
        // What it said between the last read and stopping is still in the pipe, which goes with the process.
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
        if (!pending_.empty()) {
            Heard(std::move(pending_));
            pending_.clear();
        }
        SDL_DestroyProcess(process_);
        process_ = nullptr;
        Finish(status);
    }
}

void Setup::Stop() {
    if (process_ == nullptr) {
        return;
    }
    SDL_KillProcess(process_, true);
    SDL_WaitProcess(process_, true, nullptr);
    SDL_DestroyProcess(process_);
    process_ = nullptr;
    Clear(false);
    state_ = State::Stopped;
    doing_ = "Stopped";
}

void Setup::Heard(std::string line) {
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    for (const Milestone &milestone : kMilestones) {
        if (milestone.next == stage_ + 1 && line.starts_with(milestone.heard)) {
            stage_ = milestone.next;
            doing_ = milestone.doing;
            break;
        }
    }
    said_.push_back(std::move(line));
    heard_++;
    if (said_.size() > kLinesKept) {
        said_.erase(said_.begin(), said_.begin() + static_cast<std::ptrdiff_t>(said_.size() - kLinesKept));
    }
}

void Setup::Finish(int status) {
    if (status != 0) {
        Clear(false);
        state_ = State::Failed;
        failure_ = "The converter stopped with status " + std::to_string(status) + ". What it said is below.";
        return;
    }
    // In place only now, whole: an old data folder goes once the new one is ready to take its place.
    stage_ = kStages;
    doing_ = "Putting the data in place";
    std::error_code error;
    const fs::path  data = places_.data;
    // The old data is moved aside, the new moved in, and only then is the old deleted: if the new can't go in, the old goes back.
    // The aside's name is one no player would give a folder of their own.
    fs::path aside;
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
