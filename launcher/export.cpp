#include "export.hpp"

#include <format>

#include "export_model.hpp"
#include "export_png.hpp"
#include "places.hpp"

namespace noktus::launcher {

namespace fs = std::filesystem;

Export::~Export() {
    stop_ = true;
}

bool Export::Start(Kind kind, const fs::path &data, const fs::path &into, std::string &error) {
    if (state_ == State::Running) {
        error = "An export is already running.";
        return false;
    }
    // A new folder of its own: the export never writes into one that's there.
    std::error_code   exists;
    const std::string name = kind == Kind::Models ? "Dark Cloud models" : "Dark Cloud textures";
    fs::path          out = into / name;
    for (int n = 2; fs::exists(fs::symlink_status(out, exists)) || fs::exists(fs::symlink_status(fs::path(out) += ".part", exists)); n++) {
        out = into / std::format("{} {}", name, n);
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    done_ = total_ = 0;
    stop_ = finished_ = false;
    failed_ = false;
    result_.clear();
    words_.clear();
    state_ = State::Running;
    kind_ = kind;
    worker_ = std::jthread([this, kind, data, out] {
        convert::Report report;
        report.progress = [this](const convert::RawProgress &now) {
            done_ = now.bytes;
            total_ = now.total_bytes;
            return !stop_.load();
        };
        bool        failed = false;
        std::string result;
        try {
            if (kind == Kind::Models) {
                const convert::ModelExportSummary summary = convert::ExportModels(data, out, report);
                result = std::format("Exported {} models as .glb files, their textures in them, to {}.", summary.models, ToUtf8(out));
            } else {
                const convert::ExportSummary summary = convert::ExportPng(data, out, report);
                result = std::format("Exported {} textures as PNG, with the models, to {}.", summary.pictures, ToUtf8(out));
            }
        } catch (const std::exception &failure) {
            failed = true;
            result = stop_ ? "The export was stopped. Nothing was left behind." : std::format("The export failed: {}", failure.what());
        }
        const std::scoped_lock hold(lock_);
        failed_ = failed;
        result_ = std::move(result);
        finished_ = true;
    });
    return true;
}

void Export::Stop() {
    stop_ = true;
}

void Export::Poll() {
    if (state_ != State::Running || !finished_) {
        return;
    }
    worker_.join();
    const std::scoped_lock hold(lock_);
    state_ = failed_ ? State::Failed : State::Done;
    words_ = result_;
}

float Export::progress() const {
    const std::uint64_t total = total_;
    return total > 0 ? static_cast<float>(static_cast<double>(done_) / static_cast<double>(total)) : 0.0f;
}

} // namespace noktus::launcher
