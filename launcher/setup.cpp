#include "setup.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <format>
#include <set>
#include <fstream>
#include <iterator>
#include <system_error>

#include "archive.hpp"
#include "data_version.hpp"
#include "disc.hpp"
#include "gameplay.hpp"
#include "model_handles.hpp"
#include "models.hpp"
#include "sound.hpp"
#include "textures.hpp"
#include "raw.hpp"

namespace noktus::launcher {

namespace fs = std::filesystem;

namespace {

constexpr std::size_t kLinesKept = 400;

// What a setup keeps beside its unfinished data, never in it, as what's in the data is packed whole. Which disc the files came from, by its
// index: the files are kept for the next try by their size alone, which another disc's could share.
constexpr const char *kDiscMark = ".disc";

fs::path Mark(const fs::path &target, const char *mark) {
    fs::path path = target;
    path += mark;
    return path;
}

// The archive a packing setup makes, beside its unfinished folder, until it's moved into place.
fs::path Packed(const fs::path &data) {
    fs::path path = Unfinished(data);
    path += ".zip";
    return path;
}

std::string DiscMark(const convert::Disc &disc) {
    const convert::Bytes index = convert::ReadExtent(disc.index);
    return std::format("{} {:016x}\n", index.size(), convert::Fnv1a(index));
}

// The stages an unfinished setup finished, one to a line after the build that did them, so the next setup from the same disc carries on
// after them rather than doing them again (the textures alone are minutes). A stage stopped part way isn't marked, and starts over. Another
// build's stages are all done again: a later stage relies on what an earlier one wrote, which another build may write differently.
constexpr const char *kStagesMark = ".done";

// This build, by the launcher's executable, which holds the converter. Empty if it can't be read, and then nothing is carried on from.
std::string BuildMark(const Places &places) {
    try {
        return std::format("build {:016x}", convert::Fnv1a(convert::ReadWhole(places.launcher)));
    } catch (const std::exception &) {
        return {};
    }
}

std::set<int> FinishedStages(const fs::path &target, const std::string &build) {
    std::set<int> done;
    std::ifstream stream(Mark(target, kStagesMark));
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
    std::ofstream stream(Mark(target, kStagesMark), std::ios::trunc);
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
        std::ifstream stream(Mark(target, kDiscMark), std::ios::binary);
        found.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
    }
    if (found != mark) {
        // Only once the folder is truly empty does the mark go in: a file another program held open would otherwise be kept as this disc's.
        std::error_code error;
        fs::remove_all(target, error);
        if (!error) {
            fs::create_directories(target, error);
        }
        if (!error) {
            fs::remove(Mark(target, kStagesMark), error);
        }
        if (error) {
            convert::Fail("can't empty {} of another disc's files: {}", ToUtf8(target), error.message());
        }
        std::ofstream(Mark(target, kDiscMark), std::ios::binary) << mark;
    }
}

// Each stage's share of a whole setup, as timed on the owner's desktop: the textures and models take nearly all of it.
constexpr std::array<float, Setup::kStages> kShare = {0.04f, 0.40f, 0.37f, 0.01f, 0.02f, 0.15f, 0.01f};

// What a setup's moving the old data aside left behind, if it was stopped part way. The folder and data.zip are decided together: only if
// neither place holds data did the new data never go in, and then what was moved aside is put back, the only data the player has. Otherwise
// the new data is in, and every aside goes. Their name is one no player would give their own.
constexpr const char *kAside = ".replaced-by-setup-";

std::vector<fs::path> AsidesOf(const fs::path &place) {
    std::error_code       error;
    std::vector<fs::path> asides;
    const std::string     prefix = ToUtf8(place.filename()) + kAside;
    for (fs::directory_iterator it(place.parent_path(), error), end; !error && it != end; it.increment(error)) {
        if (ToUtf8(it->path().filename()).starts_with(prefix)) {
            asides.push_back(it->path());
        }
    }
    std::ranges::sort(asides); // the last is the newest within one launcher's run, the only kind a setup stopped while moving leaves
    return asides;
}

void TidyAsides(const Places &places) {
    // Only a place known to be empty counts: one that can't be looked at may hold data.
    const auto absent = [](const fs::path &place) {
        std::error_code error;
        return fs::symlink_status(place, error).type() == fs::file_type::not_found;
    };
    const bool empty = absent(places.data) && absent(places.archive);
    for (const fs::path &place : {places.data, places.archive}) {
        std::vector<fs::path> asides = AsidesOf(place);
        std::error_code       error;
        if (empty && !asides.empty()) {
            // Kept even if it can't go back now (a file in it held open), for the next setup to try again.
            fs::rename(asides.back(), place, error);
            asides.pop_back();
        }
        for (const fs::path &aside : asides) {
            fs::remove_all(aside, error);
        }
    }
}

// Every file in a folder, in bytes.
std::uint64_t SizeOf(const fs::path &folder) {
    std::uint64_t   size = 0;
    std::error_code error;
    for (fs::recursive_directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        std::error_code kind;
        if (it->is_regular_file(kind)) {
            size += it->file_size(kind);
        }
    }
    return size;
}

constexpr std::array<const char *, Setup::kStages> kDoing = {
    "Copying the disc's files",
    "Converting the textures",
    "Converting the models",
    "Writing the gameplay documents",
    "Converting the sound",
    "Packing the data",
    "Putting the data in place",
};

} // namespace

Setup::~Setup() {
    Stop();
}

bool Setup::Start(const Places &places, const fs::path &disc, bool pack, std::string &error) {
    if (state_ == State::Running) {
        error = "A setup is already running.";
        return false;
    }
    std::error_code found;
    // What the game ships for the setup, checked now rather than minutes in.
    if (!fs::exists(GameplayDocuments(places), found)) {
        error = "The game's own files for the setup aren't beside the launcher: " + ToUtf8(GameplayDocuments(places)) +
                " is missing. Reinstall the game.";
        return false;
    }
    places_ = places;
    disc_ = disc;
    said_.clear();
    heard_ = 0;
    failure_.clear();
    // The game looks for data.zip beside the data's own place, which for a linked folder isn't where the link leads.
    pack_ = pack && !places.linked;
    if (pack && places.linked) {
        Heard("The data folder is a link to another place, so the data stays a folder there rather than being packed.");
    }

    build_ = BuildMark(places);
    // What an earlier setup made is kept: the next carries on from the stages it finished. Launchers before 2026-11-28 kept dcdata's
    // scratch files beside it, which a stopped one could leave behind, and their marks inside the folder, which would be packed with it: the
    // disc's moves out, keeping the files copied, and the stages' goes, as another build's.
    {
        const fs::path  target = Unfinished(places.data);
        fs::path        scratch = places.data;
        scratch += ".partial.stage";
        std::error_code ignored;
        fs::remove_all(scratch, ignored);
        if (fs::exists(target / ".setup-disc", ignored)) {
            fs::rename(target / ".setup-disc", Mark(target, kDiscMark), ignored);
        }
        fs::remove(target / ".setup-done", ignored);
        TidyAsides(places);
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
    // The gameplay documents are always written again: they take no time, and the game's own may have changed with the same launcher. So
    // is the packing, which packs whatever is in the folder now.
    while (next < kStages && next != 4 && next != 6 && done.contains(next)) {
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
                // Before the unfinished folder is emptied for another disc: a disc that's refused takes nothing with it.
                convert::CheckSupported(opened);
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
            RunOnWorker([target](const convert::Report &report) { convert::PublishModels(target, report); });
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
        case 6:
            if (!pack_) {
                doing_ = "Finishing the data";
            }
            // The version goes in last, so data only says it's whole once it is. Packed, the data is one file, which the game reads faster
            // than thousands, most of all where every file opened is scanned (Windows).
            RunOnWorker([target, packed = Packed(places_.data), pack = pack_](const convert::Report &report) {
                // A stage stopped part way leaves its unfinished files, which its next run writes beside rather than over.
                std::error_code error;
                std::vector<fs::path> partial;
                for (fs::recursive_directory_iterator it(target, error), end; !error && it != end; it.increment(error)) {
                    std::error_code kind;
                    if (it->path().extension() == ".part" && it->is_regular_file(kind)) {
                        partial.push_back(it->path());
                    }
                }
                for (const fs::path &file : partial) {
                    fs::remove(file, error);
                }
                // The disc's model files, converted, give way to handles naming them (route C): the game reads only the documents.
                convert::ReplaceModelsWithHandles(target, report);
                convert::WriteDataVersion(target);
                fs::remove(packed, error);
                if (!pack) {
                    report.say("the data stays a folder");
                    return;
                }
                // Until it's in place, the archive sits beside the folder it's made from: as much room again.
                const std::uint64_t needed = SizeOf(target) + (std::uint64_t{64} << 20);
                const fs::space_info room = fs::space(packed.parent_path(), error);
                if (!error && room.available < needed) {
                    convert::Fail("there isn't room to pack the data: it needs {:.1f} GB, and {:.1f} GB is free. Make room, or set up again "
                                  "without packing.",
                                  static_cast<double>(needed) / 1e9, static_cast<double>(room.available) / 1e9);
                }
                const std::uint64_t size = convert::PackData(target, packed, report);
                report.say(std::format("packed the data into one file of {:.2f} GB", static_cast<double>(size) / 1e9));
            });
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

// The old data is moved aside, the new moved in, and only then is the old deleted: if the new can't go in, the old goes back. The old is a
// folder, data.zip beside it, or both, and all of it goes: the game reads data.zip before any folder, and a folder beside the new archive
// would only take room. The aside's name is one no player would give their own.
void Setup::PutInPlace() {
    std::error_code error;
    const fs::path  data = places_.data;
    const fs::path  archive = places_.archive;
    const fs::path  from = pack_ ? Packed(data) : Unfinished(data);
    const fs::path  to = pack_ ? archive : data;
    const std::string stamp = kAside + std::format("{:020}", SDL_GetTicks());

    std::vector<std::pair<fs::path, fs::path>> moved; // each old thing's place, and where it went
    const auto put_back = [&] {
        std::error_code back;
        bool            all = true;
        for (const auto &[place, aside] : moved) {
            fs::rename(aside, place, back);
            all = all && !back;
        }
        return all;
    };
    for (const fs::path &old : {data, archive}) {
        if (!fs::exists(fs::symlink_status(old, error))) {
            continue;
        }
        fs::path aside = old;
        aside += stamp;
        fs::rename(old, aside, error);
        if (error) {
            const bool back = put_back();
            state_ = State::Failed;
            failure_ = "Can't move the old data aside: " + error.message() + ". The new data is in " + ToUtf8(from) +
                       (back ? ", and the old data is where it was." : ", and some of the old data is in " + ToUtf8(moved.front().second) + ".");
            return;
        }
        moved.emplace_back(old, aside);
    }
    fs::rename(from, to, error);
    if (error) {
        const bool back = put_back();
        state_ = State::Failed;
        failure_ = "Can't move the data into place: " + error.message() + ". The new data is in " + ToUtf8(from) +
                   (moved.empty() ? std::string(".") : back ? ", and the old data is back where it was." : ", and the old data is beside it, named " + stamp + ".");
        return;
    }
    for (const auto &[place, aside] : moved) {
        fs::remove_all(aside, error);
    }
    if (pack_) {
        fs::remove_all(Unfinished(data), error); // all of it is in the archive
    }
    fs::remove(Mark(Unfinished(data), kDiscMark), error);
    fs::remove(Mark(Unfinished(data), kStagesMark), error);
    state_ = State::Done;
    doing_ = "Done";
}

} // namespace noktus::launcher
