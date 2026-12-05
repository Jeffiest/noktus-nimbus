// noktus-convert: the game's data from the player's own disc, on the command line (docs/LAUNCHER_PLAN.md). The launcher runs the same stages.

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string_view>

#include "disc.hpp"
#include "raw.hpp"
#include "gameplay.hpp"
#include "sound.hpp"
#include "textures.hpp"
#include "models.hpp"
#include "model_handles.hpp"
#include "data_version.hpp"
#include "archive.hpp"
#include "export_model.hpp"
#include "export_png.hpp"

namespace {

int Usage() {
    std::fputs("usage: noktus-convert raw <disc image or folder> <data folder>\n"
               "       noktus-convert gameplay <the game's gameplay documents> <data folder>\n"
               "       noktus-convert sound <data folder>\n"
               "       noktus-convert textures <data folder>\n"
               "       noktus-convert models <data folder> [motion names table]\n"
               "       noktus-convert handles <data folder>\n"
               "       noktus-convert pack <data folder> [output.zip]\n"
               "       noktus-convert export-png <data folder or data.zip> <new folder>\n"
               "       noktus-convert export-model <data folder or data.zip> <new folder>\n"
               "  raw   the disc's files as the game reads them, with its fixes, data.hd2 and languages.json\n"
               "  gameplay  the game's tables as documents, from assets/gameplay beside it\n"
               "  sound the sound packs in a raw data folder, published for the audio engine\n"
               "  textures  the pictures in a raw data folder, baked as KTX2 with their documents under textures/\n"
               "  models    the models in a raw data folder, published as glTF with their sidecars and models.json\n"
               "  handles   once the models are published, the disc's model files replaced by handles naming them (the setup's last step)\n"
               "  pack  the data folder as one stored ZIP for the game, by default data.zip beside it\n"
               "  export-png  the textures as PNG, their documents naming those, with the models' glTF: the files to mod from\n"
               "  export-model  each model as a .glb of its own with its pictures, for Blender, and what the game knows of it beside it\n",
               stderr);
    return 2;
}

std::filesystem::path Path(const char *text) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t *>(text), std::strlen(text)));
}

int Sound(const std::filesystem::path &data) {
    using namespace noktus::convert;
    const auto started = std::chrono::steady_clock::now();
    Report     report;
    report.say = [](std::string_view line) { std::printf("%.*s\n", static_cast<int>(line.size()), line.data()); };
    const std::size_t packs = PublishSound(data, report);
    std::printf("%zu sound packs in %.1f s\n", packs, std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count());
    return 0;
}

int Textures(const std::filesystem::path &data) {
    using namespace noktus::convert;
    Report report;
    report.say = [](std::string_view line) { std::printf("%.*s\n", static_cast<int>(line.size()), line.data()); };
    int last = -1;
    report.progress = [&last](const RawProgress &now) {
        const int percent = now.total_bytes == 0 ? 100 : static_cast<int>(now.bytes * 100 / now.total_bytes);
        if (percent / 10 != last / 10) {
            std::printf("textures: %d%%\n", percent);
            std::fflush(stdout);
            last = percent;
        }
        return true;
    };
    PublishTextures(data, report);
    return 0;
}

int Models(const std::filesystem::path &data, const std::filesystem::path &names) {
    using namespace noktus::convert;
    Report report;
    report.say = [](std::string_view line) { std::printf("%.*s\n", static_cast<int>(line.size()), line.data()); };
    int last = -1;
    report.progress = [&last](const RawProgress &now) {
        const int percent = now.total_bytes == 0 ? 100 : static_cast<int>(now.bytes * 100 / now.total_bytes);
        if (percent / 10 != last / 10) {
            std::printf("models: %d%%\n", percent);
            std::fflush(stdout);
            last = percent;
        }
        return true;
    };
    PublishModels(data, report, 0, names);
    return 0;
}

int Pack(const std::filesystem::path &data, std::filesystem::path zip) {
    using namespace noktus::convert;
    const auto started = std::chrono::steady_clock::now();
    if (zip.empty()) {
        zip = std::filesystem::weakly_canonical(data).parent_path() / "data.zip";
    }
    // Never over the player's archive by accident: the launcher packs to a name of its own and moves it into place.
    std::error_code error;
    if (std::filesystem::exists(std::filesystem::symlink_status(zip, error))) {
        Fail("{} is already there; choose another output", Text(zip));
    }
    Report report;
    report.say = [](std::string_view line) { std::printf("%.*s\n", static_cast<int>(line.size()), line.data()); };
    int last = -1;
    report.progress = [&last](const RawProgress &now) {
        const int percent = now.total_bytes == 0 ? 100 : static_cast<int>(now.bytes * 100 / now.total_bytes);
        if (percent / 10 != last / 10) {
            std::printf("packing: %d%% (%zu of %zu files)\n", percent, now.files, now.total_files);
            std::fflush(stdout);
            last = percent;
        }
        return true;
    };
    const std::uint64_t size = PackData(data, zip, report);
    std::printf("%llu bytes in %.1f s\n", static_cast<unsigned long long>(size),
                std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count());
    return 0;
}

int ExportPngs(const std::filesystem::path &data, const std::filesystem::path &out) {
    using namespace noktus::convert;
    const auto started = std::chrono::steady_clock::now();
    Report     report;
    int        last = -1;
    report.progress = [&last](const RawProgress &now) {
        const int percent = now.total_bytes == 0 ? 100 : static_cast<int>(now.bytes * 100 / now.total_bytes);
        if (percent / 10 != last / 10) {
            std::printf("exporting: %d%% (%zu of %zu files)\n", percent, now.files, now.total_files);
            std::fflush(stdout);
            last = percent;
        }
        return true;
    };
    const ExportSummary summary = ExportPng(data, out, report);
    std::printf("%zu pictures as PNG, %zu texture documents and %zu other files in %s, in %.1f s\n", summary.pictures, summary.documents,
                summary.copied, Text(out).c_str(), std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count());
    return 0;
}

int ExportGlbs(const std::filesystem::path &data, const std::filesystem::path &out) {
    using namespace noktus::convert;
    const auto started = std::chrono::steady_clock::now();
    Report     report;
    int        last = -1;
    report.progress = [&last](const RawProgress &now) {
        const int percent = now.total_bytes == 0 ? 100 : static_cast<int>(now.bytes * 100 / now.total_bytes);
        if (percent / 10 != last / 10) {
            std::printf("exporting: %d%% (%zu of %zu bundles)\n", percent, now.files, now.total_files);
            std::fflush(stdout);
            last = percent;
        }
        return true;
    };
    const ModelExportSummary summary = ExportModels(data, out, report);
    std::printf("%zu models from %zu bundles, with %zu pictures (%zu missing), in %s, in %.1f s\n", summary.models, summary.bundles, summary.pictures,
                summary.missing, Text(out).c_str(), std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count());
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    const bool sound = argc == 3 && std::string_view(argv[1]) == "sound";
    const bool textures = argc == 3 && std::string_view(argv[1]) == "textures";
    const bool gameplay = argc == 4 && std::string_view(argv[1]) == "gameplay";
    const bool models = (argc == 3 || argc == 4) && std::string_view(argv[1]) == "models";
    const bool pack = (argc == 3 || argc == 4) && std::string_view(argv[1]) == "pack";
    const bool handles = argc == 3 && std::string_view(argv[1]) == "handles";
    const bool export_png = argc == 4 && std::string_view(argv[1]) == "export-png";
    const bool export_model = argc == 4 && std::string_view(argv[1]) == "export-model";
    if (!sound && !textures && !gameplay && !models && !handles && !pack && !export_png && !export_model && (argc != 4 || std::string_view(argv[1]) != "raw")) {
        return Usage();
    }
    using namespace noktus::convert;
    try {
        if (sound) {
            return Sound(Path(argv[2]));
        }
        if (textures) {
            return Textures(Path(argv[2]));
        }
        if (models) {
            return Models(Path(argv[2]), argc == 4 ? Path(argv[3]) : std::filesystem::path());
        }
        if (handles) {
            Report report;
            report.say = [](std::string_view line) { std::printf("%.*s\n", static_cast<int>(line.size()), line.data()); };
            ReplaceModelsWithHandles(Path(argv[2]), report);
            // The setup's last step: data a setup had finished, at an earlier layout, is now of this one, as the launcher marks it. Data
            // never finished stays unmarked, so the game doesn't take a folder only some stages ran in for a whole one.
            if (const std::optional<int> was = ReadDataVersion(Path(argv[2]), {}); was && *was >= 2) {
                WriteDataVersion(Path(argv[2]));
            } else {
                std::printf("the data wasn't a finished setup's, so it stays unmarked\n");
            }
            return 0;
        }
        if (export_png) {
            return ExportPngs(Path(argv[2]), Path(argv[3]));
        }
        if (export_model) {
            return ExportGlbs(Path(argv[2]), Path(argv[3]));
        }
        if (pack) {
            return Pack(Path(argv[2]), argc == 4 ? Path(argv[3]) : std::filesystem::path());
        }
        if (gameplay) {
            Report report;
            report.say = [](std::string_view line) { std::printf("%.*s\n", static_cast<int>(line.size()), line.data()); };
            PublishGameplay(Path(argv[2]), Path(argv[3]), report);
            return 0;
        }
        const auto started = std::chrono::steady_clock::now();
        const Disc disc = OpenDisc(Path(argv[2]));
        std::printf("source: %s (%s)\n", argv[2], disc.image ? "disc image" : "folder");
        Report report;
        report.say = [](std::string_view line) { std::printf("%.*s\n", static_cast<int>(line.size()), line.data()); };
        int last = -1;
        report.progress = [&last](const RawProgress &now) {
            const int percent = now.total_bytes == 0 ? 100 : static_cast<int>(now.bytes * 100 / now.total_bytes);
            if (percent / 10 != last / 10) {
                std::printf("copying: %d%% (%zu of %zu files)\n", percent, now.files, now.total_files);
                std::fflush(stdout);
                last = percent;
            }
            return true;
        };
        const RawSummary summary = ExtractRaw(disc, Path(argv[3]), report);
        std::printf("release: %s\n", summary.release.c_str());
        std::printf("%zu files (%llu bytes): %zu written, %zu kept, in %.1f s\n", summary.files, static_cast<unsigned long long>(summary.bytes),
                    summary.written, summary.kept, std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count());
        return 0;
    } catch (const Failure &failure) {
        std::fprintf(stderr, "noktus-convert: %s\n", failure.what());
        return 1;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "noktus-convert: %s\n", error.what());
        return 1;
    }
}
