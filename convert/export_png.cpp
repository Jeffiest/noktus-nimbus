#include "export_png.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <format>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "archive.hpp"
#include "bytes.hpp"
#include "index.hpp"
#include "ktx2.hpp"
#include "png.hpp"

namespace noktus::convert {

namespace fs = std::filesystem;

namespace {

constexpr auto          kReportEvery = std::chrono::milliseconds(100);
constexpr std::uint64_t kLargestDocument = std::uint64_t{64} << 20;

std::string Lower(std::string_view text) {
    std::string lower(text);
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); });
    return lower;
}

fs::path FromName(std::string_view name) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t *>(name.data()), name.size()));
}

// A name the export can write under its folder: relative, '/' between plain parts. An archive or a folder could hold any other.
bool Plain(std::string_view name) {
    if (name.empty() || name.front() == '/' || name.find('\\') != std::string_view::npos || name.find(':') != std::string_view::npos) {
        return false;
    }
    for (std::size_t at = 0;;) {
        const std::size_t      slash = name.find('/', at);
        const std::string_view part = name.substr(at, slash - at);
        if (part.empty() || part == "." || part == "..") {
            return false;
        }
        if (slash == std::string_view::npos) {
            return true;
        }
        at = slash + 1;
    }
}

// A document's level, from the data's root: its folder, then the level's own path, with any ".." taken back. None if it climbs out.
std::optional<std::string> LevelPath(std::string_view document, std::string_view level) {
    std::vector<std::string_view> parts;
    const auto                    add = [&parts](std::string_view path) {
        for (std::size_t at = 0;;) {
            const std::size_t      slash = path.find('/', at);
            const std::string_view part = path.substr(at, slash - at);
            if (part == "..") {
                if (parts.empty()) {
                    return false;
                }
                parts.pop_back();
            } else if (!part.empty() && part != ".") {
                parts.push_back(part);
            }
            if (slash == std::string_view::npos) {
                return true;
            }
            at = slash + 1;
        }
    };
    const std::size_t slash = document.rfind('/');
    if (!add(slash == std::string_view::npos ? std::string_view() : document.substr(0, slash)) || !add(level)) {
        return std::nullopt;
    }
    std::string path;
    for (const std::string_view part : parts) {
        path += path.empty() ? "" : "/";
        path += part;
    }
    return path;
}

// Every level a document names, wherever its entries keep them (a picture's, a variant's): each string ending .ktx2 in a "levels" list.
void ForEachLevel(nlohmann::json &node, const std::function<void(nlohmann::json &)> &visit) {
    if (node.is_object()) {
        for (auto &[key, value] : node.items()) {
            if (key == "levels" && value.is_array()) {
                for (nlohmann::json &level : value) {
                    if (level.is_string() && Lower(level.get<std::string>()).ends_with(".ktx2")) {
                        visit(level);
                    }
                }
            } else {
                ForEachLevel(value, visit);
            }
        }
    } else if (node.is_array()) {
        for (nlohmann::json &each : node) {
            ForEachLevel(each, visit);
        }
    }
}

std::string AsPng(std::string_view ktx2) {
    return std::string(ktx2.substr(0, ktx2.size() - 5)) + ".png";
}

/** The data's files, from a folder or its data.zip, by name ('/' between parts, as the archive has them). */
class Source {
public:
    explicit Source(const fs::path &data) {
        std::error_code error;
        if (fs::is_regular_file(data, error)) {
            archive_ = std::make_unique<StoredArchive>(data);
            for (const StoredFile &file : archive_->files()) {
                if (!file.name.ends_with('/')) { // a folder's own entry, which pack never writes
                    files_.push_back({file.name, file.size, archive_index_++});
                } else {
                    archive_index_++;
                }
            }
            return;
        }
        if (!fs::is_directory(data, error)) {
            Fail("{} is neither a data folder nor a data.zip", Text(data));
        }
        folder_ = data;
        // Symbolic links aren't followed: what's exported is what's in the folder.
        for (fs::recursive_directory_iterator it(data, error), end; !error && it != end; it.increment(error)) {
            if (it->is_symlink(error) || !it->is_regular_file(error)) {
                continue;
            }
            const std::u8string name = it->path().lexically_relative(data).generic_u8string();
            files_.push_back({std::string(name.begin(), name.end()), it->file_size(error), 0});
        }
        if (error) {
            Fail("can't list {}: {}", Text(data), error.message());
        }
    }

    struct File {
        std::string   name;
        std::uint64_t size = 0;
        std::size_t   index = 0; // in the archive
    };

    const std::vector<File> &files() const { return files_; }

    Bytes Read(const File &file, std::uint64_t most = UINT64_MAX) const {
        if (archive_) {
            return archive_->Read(file.index, most);
        }
        if (file.size > most) {
            Fail("{} is {} bytes, more than the {} expected", file.name, file.size, most);
        }
        return ReadWhole(folder_ / FromName(file.name));
    }

private:
    std::unique_ptr<StoredArchive> archive_;
    std::size_t                    archive_index_ = 0;
    fs::path                       folder_;
    std::vector<File>              files_;
};

struct Job {
    const Source::File *file = nullptr;
    bool                picture = false; // a KTX2 to write as PNG; otherwise copied
};

struct Exporting {
    const Source              &source;
    const fs::path            &out;
    std::vector<Job>           jobs; // largest first, so the big ones don't finish last on one thread
    std::atomic<std::size_t>   next = 0;
    std::atomic<std::size_t>   done = 0;
    std::atomic<std::uint64_t> bytes = 0;
    std::atomic<bool>          stop = false;
    std::mutex                 failure_lock;
    std::exception_ptr         failure;

    void Work() {
        try {
            for (std::size_t i; !stop && (i = next.fetch_add(1)) < jobs.size();) {
                const Job   &job = jobs[i];
                const Bytes  bytes_in = source.Read(*job.file);
                if (job.picture) {
                    Rgba8 picture;
                    try {
                        picture = ReadKtx2(bytes_in);
                    } catch (const Failure &failure) {
                        Fail("{}: {}", job.file->name, failure.what());
                    }
                    WriteWhole(out / FromName(AsPng(job.file->name)), Png(picture.width, picture.height, picture.rgba));
                } else {
                    WriteWhole(out / FromName(job.file->name), bytes_in);
                }
                bytes += job.file->size;
                done++;
            }
        } catch (...) {
            std::lock_guard lock(failure_lock);
            if (!failure) {
                failure = std::current_exception();
            }
            stop = true;
        }
    }
};

} // namespace

ExportSummary ExportPng(const fs::path &data, const fs::path &out, const Report &report, unsigned threads) {
    std::error_code error;
    if (fs::exists(fs::symlink_status(out, error))) {
        Fail("{} is there already: the export goes into a folder of its own", Text(out));
    }
    fs::path part = out;
    part += ".part";
    if (fs::exists(fs::symlink_status(part, error))) {
        Fail("{} is there already, from an export that didn't finish: remove it first", Text(part));
    }

    // Not into the data itself: a later pack would carry a second copy of every picture into data.zip.
    if (fs::is_directory(data, error)) {
        // Absolute first: a path none of whose parts exist comes back from weakly_canonical as it went in, relative.
        const fs::path folder = fs::weakly_canonical(fs::absolute(data, error), error);
        const fs::path into = fs::weakly_canonical(fs::absolute(out, error), error);
        const auto [ends, at] = std::ranges::mismatch(folder, into);
        if (!error && ends == folder.end()) {
            Fail("{} is inside the data it exports: choose a folder outside {}", Text(out), Text(data));
        }
    }

    const Source source(data);
    // What goes: every KTX2 under textures/, the documents, the rest of textures/, and the models' files.
    std::vector<const Source::File *> documents;
    std::vector<Job>                  jobs;
    std::set<std::string>             pictures; // folded
    std::set<std::string>             outputs;  // folded: two names one file system takes for one would overwrite each other
    std::uint64_t                     total = 0;
    for (const Source::File &file : source.files()) {
        const std::string lower = Lower(file.name);
        const bool        texture = lower.starts_with("textures/");
        const bool        model = lower.ends_with(".gltf") || lower.ends_with(".gltf.bin") || lower.ends_with(".game.json") || lower == "models.json" ||
                                    lower == "model_meshes.json";
        if (!texture && !model) {
            continue;
        }
        if (!Plain(file.name)) {
            Fail("the data names a file {}, which can't be written under the export's folder", file.name);
        }
        const std::string written = FoldPath(texture && lower.ends_with(".ktx2") ? AsPng(file.name) : file.name);
        if (!outputs.insert(written).second) {
            Fail("the data has two files that would both be written as {}", written);
        }
        if (texture && lower.ends_with(".json")) {
            documents.push_back(&file);
        } else {
            const bool picture = texture && lower.ends_with(".ktx2");
            if (picture) {
                pictures.insert(FoldPath(file.name));
            }
            jobs.push_back({&file, picture});
            total += file.size;
        }
    }
    if (documents.empty() && pictures.empty()) {
        Fail("{} has no baked textures to export", Text(data));
    }

    ExportSummary summary;
    try {
        fs::create_directories(part, error);
        if (error) {
            Fail("can't make {}: {}", Text(part), error.message());
        }
        // The documents first, on this thread: each level checked to be a picture the data has, then named as its PNG.
        for (const Source::File *file : documents) {
            const Bytes    bytes = source.Read(*file, kLargestDocument);
            nlohmann::json document = nlohmann::json::parse(bytes.begin(), bytes.end(), nullptr, false);
            if (document.is_discarded()) {
                Fail("{} isn't JSON", file->name);
            }
            ForEachLevel(document, [&](nlohmann::json &level) {
                const std::string          name = level.get<std::string>();
                const std::optional<std::string> path = LevelPath(file->name, name);
                if (!path || !pictures.contains(FoldPath(*path))) {
                    Fail("{} names a picture the data doesn't have: {}", file->name, name);
                }
                level = AsPng(name);
            });
            // As the texture stage writes them.
            const std::string text = document.dump(2) + "\n";
            WriteWhole(part / FromName(file->name), std::span(reinterpret_cast<const unsigned char *>(text.data()), text.size()));
            summary.documents++;
        }

        Exporting exporting{source, part, std::move(jobs)};
        std::ranges::stable_sort(exporting.jobs, [](const Job &a, const Job &b) { return a.file->size > b.file->size; });
        const unsigned count = threads != 0 ? threads : std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
        {
            std::vector<std::jthread> workers;
            try {
                for (unsigned i = 0; i < count; i++) {
                    workers.emplace_back([&exporting] { exporting.Work(); });
                }
                // Progress from this thread, so the caller's callback never runs on a worker.
                while (exporting.done < exporting.jobs.size() && !exporting.stop) {
                    std::this_thread::sleep_for(kReportEvery);
                    if (!report.progress(RawProgress{exporting.bytes, total, exporting.done, exporting.jobs.size()})) {
                        exporting.stop = true;
                    }
                }
            } catch (...) {
                exporting.stop = true; // the workers are joined as this leaves: stopped first
                throw;
            }
        }
        if (exporting.failure) {
            std::rethrow_exception(exporting.failure);
        }
        if (exporting.done < exporting.jobs.size()) {
            Fail("stopped while exporting");
        }
        report.progress(RawProgress{total, total, exporting.jobs.size(), exporting.jobs.size()});
        for (const Job &job : exporting.jobs) {
            (job.picture ? summary.pictures : summary.copied)++;
        }
        fs::rename(part, out, error);
        if (error) {
            Fail("can't move {} to {}: {}", Text(part), Text(out), error.message());
        }
    } catch (...) {
        std::error_code ignored;
        fs::remove_all(part, ignored);
        throw;
    }
    return summary;
}

} // namespace noktus::convert
