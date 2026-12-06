// The launcher: sets the game up from the player's disc, looks after its datapacks, and starts it (docs/LAUNCHER_PLAN.md).

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>
#include <nlohmann/json.hpp>

#include "data_version.hpp"
#include "disc_finder.hpp"
#include "export.hpp"
#include "look.hpp"
#include "packs.hpp"
#include "places.hpp"
#include "saves.hpp"
#include "setup.hpp"
#include "update.hpp"

namespace noktus::launcher {

namespace fs = std::filesystem;

namespace {

constexpr int kWidth = 900;
constexpr int kHeight = 640;

enum class Page { Play, Setup, Mods, Updates };

struct Launcher {
    SDL_Window   *window = nullptr;
    Fonts         fonts;
    bool          wizard = false; // a first start, with no data: the setup's steps alone, until the game is set up
    Places        places;
    DataState     data = DataState::Missing;
    std::optional<int> version; // the data's layout, if there's data
    bool          pack = true;  // set up as data.zip
    bool          page_chosen = false; // the first page is chosen for the player, from the data's state; after that the tabs are theirs
    std::string   disc;                // what the player picked, as text
    std::string   message;             // a problem to show, in words
    SDL_Process  *playing = nullptr;   // the game, which a Flatpak's launcher waits for, hidden
    DiscFinder    finder;              // looks for the disc while the game isn't set up
    bool          finder_heard = false;
    std::vector<std::string> found_discs; // what it found, as text
    Setup         setup;
    std::unique_ptr<Updater> updater;
    bool          check_updates = true; // when the launcher opens: the player's setting
    std::optional<Channel> channel; // which releases, once the player picks; until then the build's own (FollowedChannel)
    PackList      packs;
    bool          packs_changed = false;
    std::string   packs_saved;
    bool          quit = false;
    SDL_Mutex    *picked_lock = nullptr;
    std::string   picked;       // from the file dialog's own thread
    std::string   picked_saves; // likewise, a folder of saves to copy
    std::string   picked_export; // likewise, where to export the textures or the models
    Export::Kind  picked_kind = Export::Kind::Textures; // which, with the folder picked for it
    Export        exporting;     // the textures as PNG, for mod makers
    std::vector<ChronicleSaves> chronicle_saves; // Chronicle's, found where it keeps them, offered while this game has none
    bool          offer_chronicle_saves = true;  // the player's setting: false once they say not to ask again
    std::string   saves_note;                    // what the last copy did
};

std::string FileUrl(const fs::path &path) {
    std::string text = ToUtf8(path);
#ifdef _WIN32
    std::ranges::replace(text, '\\', '/');
    text.insert(0, "/");
#endif
    std::string url = "file://";
    for (const unsigned char c : text) {
        if (std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~' || c == ':') {
            url += static_cast<char>(c);
        } else {
            url += std::format("%{:02X}", c);
        }
    }
    return url;
}

void Open(Launcher &launcher, const fs::path &folder) {
    std::error_code error;
    fs::create_directories(folder, error);
    if (!SDL_OpenURL(FileUrl(folder).c_str())) {
        launcher.message = std::string("Can't open the folder: ") + SDL_GetError();
    }
}

void Refresh(Launcher &launcher) {
    launcher.data = Examine(launcher.places);
    launcher.version = DataVersionOf(launcher.places, launcher.data);
    launcher.packs = ReadPacks(launcher.places);
    launcher.packs_changed = false;
}

void SDLCALL Picked(void *user, const char *const *files, int) {
    auto *launcher = static_cast<Launcher *>(user);
    if (files != nullptr && files[0] != nullptr) {
        SDL_LockMutex(launcher->picked_lock);
        launcher->picked = files[0];
        SDL_UnlockMutex(launcher->picked_lock);
    }
}

void SaveSettings(Launcher &launcher); // with the settings, below

// Each export's own, so the kind comes back with its folder: a dialog that doesn't hold the window could have the other button pressed meanwhile.
void PickedExport(void *user, const char *const *files, Export::Kind kind) {
    auto *launcher = static_cast<Launcher *>(user);
    if (files != nullptr && files[0] != nullptr) {
        SDL_LockMutex(launcher->picked_lock);
        launcher->picked_export = files[0];
        launcher->picked_kind = kind;
        SDL_UnlockMutex(launcher->picked_lock);
    }
}

void SDLCALL PickedTextureExport(void *user, const char *const *files, int) {
    PickedExport(user, files, Export::Kind::Textures);
}

void SDLCALL PickedModelExport(void *user, const char *const *files, int) {
    PickedExport(user, files, Export::Kind::Models);
}

void SDLCALL PickedSaves(void *user, const char *const *files, int) {
    auto *launcher = static_cast<Launcher *>(user);
    if (files != nullptr && files[0] != nullptr) {
        SDL_LockMutex(launcher->picked_lock);
        launcher->picked_saves = files[0];
        SDL_UnlockMutex(launcher->picked_lock);
    }
}

void CopySaves(Launcher &launcher, const ChronicleSaves &saves) {
    std::string error;
    fs::path    aside;
    if (CopyChronicleSaves(saves.folder, launcher.places.save, error, &aside)) {
        launcher.saves_note = std::format("Copied {} {} from {}. Chronicle's own are as they were.", saves.count, saves.count == 1 ? "save" : "saves",
                                          ToUtf8(saves.folder));
        if (!aside.empty()) {
            launcher.saves_note += std::format(" The saves folder that was here, which held no saves, is now {}.", ToUtf8(aside));
        }
        launcher.chronicle_saves.clear();
    } else {
        launcher.message = error;
    }
}

// What the game writes goes to chronicle.log in the save folder, the run before kept as chronicle.previous.log: started from here it has no
// terminal, and a report needs it. If the log can't be written the game starts all the same.
SDL_IOStream *OpenGameLog(const Launcher &launcher) {
    std::error_code error;
    fs::create_directories(launcher.places.save, error);
    const fs::path log = launcher.places.save / "chronicle.log";
    fs::rename(log, launcher.places.save / "chronicle.previous.log", error);
    return SDL_IOFromFile(ToUtf8(log).c_str(), "w");
}

void Play(Launcher &launcher) {
    const std::string game = ToUtf8(launcher.places.game);
    const char       *args[] = {game.c_str(), nullptr};
    SDL_IOStream     *log = OpenGameLog(launcher);
    SDL_PropertiesID  properties = SDL_CreateProperties();
    SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, args);
    SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
    if (log != nullptr) {
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_REDIRECT);
        SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_POINTER, log);
        SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    }
    SDL_Process *process = SDL_CreateProcessWithProperties(properties);
    SDL_DestroyProperties(properties);
    // The game has its own copy of the file now.
    if (log != nullptr) {
        SDL_CloseIO(log);
    }
    if (process == nullptr) {
        launcher.message = std::string("Can't start the game: ") + SDL_GetError();
        return;
    }
    // A Flatpak's sandbox ends with the process it started, taking the game with it if that's this launcher, so there the launcher hides and
    // waits for the game. Elsewhere the game carries on once this has gone.
    if (SDL_getenv("FLATPAK_ID") != nullptr) {
        launcher.playing = process;
        SDL_HideWindow(launcher.window);
        return;
    }
    SDL_DestroyProcess(process);
    launcher.quit = true;
}

const char *DataWords(DataState state) {
    switch (state) {
        case DataState::Missing:
            return "Not set up yet.";
        case DataState::Unfinished:
            return "Not set up: an earlier setup didn't finish. Setting up carries on from it.";
        case DataState::Folder:
            return "Set up.";
        case DataState::Archive:
            return "Set up, packed as data.zip.";
    }
    return "";
}

// Whether the data is as this launcher sets it up, in words, or nothing if it is.
const char *AgeWords(const Launcher &launcher) {
    if (launcher.data != DataState::Folder && launcher.data != DataState::Archive) {
        return nullptr;
    }
    if (!launcher.version) {
        return nullptr;
    }
    if (*launcher.version < convert::kDataVersion) {
        return "It was set up by an older version, and this game needs it set up again: do it on the Setup page.";
    }
    if (*launcher.version > convert::kDataVersion) {
        return "It was set up by a newer launcher than this one.";
    }
    return nullptr;
}

// Data the game plays: there, and of a layout it reads, which an older version's may not be.
bool Ready(const Launcher &launcher) {
    return (launcher.data == DataState::Folder || launcher.data == DataState::Archive) && launcher.version &&
           *launcher.version >= convert::kDataVersion;
}

void PlayPage(Launcher &launcher) {
    std::error_code error;
    const bool      game = fs::exists(launcher.places.game, error);
    if (const char *age = AgeWords(launcher)) { // the header says whether it's set up
        ImGui::TextWrapped("%s", age);
    }
    ImGui::Spacing();
    ImGui::BeginDisabled(!Ready(launcher) || !game || launcher.setup.state() == Setup::State::Running);
    if (PrimaryButton(launcher.fonts, "Play", ImVec2(ImGui::GetFontSize() * 9.0f, ImGui::GetFontSize() * 2.6f))) {
        Play(launcher);
    }
    ImGui::EndDisabled();
    if (!game) {
        ImGui::TextWrapped("The game isn't beside the launcher: %s", ToUtf8(launcher.places.game).c_str());
    } else if (!Ready(launcher) && AgeWords(launcher) == nullptr) {
        ImGui::TextWrapped("Set the game up from your disc first, on the Setup page.");
    }
    // Chronicle's saves, while this game has none of its own.
    if (!launcher.chronicle_saves.empty() && launcher.offer_chronicle_saves) {
        const ChronicleSaves &found = launcher.chronicle_saves.front();
        ImGui::Spacing();
        ImGui::Spacing();
        Heading(launcher.fonts, "Your saves from Chronicle");
        ImGui::TextWrapped("Chronicle has %d %s in %s. Copy %s here to carry on? Chronicle's own stay as they are.", found.count,
                           found.count == 1 ? "save" : "saves", ToUtf8(found.folder).c_str(), found.count == 1 ? "it" : "them");
        if (ImGui::Button(found.count == 1 ? "Copy it" : "Copy them")) {
            CopySaves(launcher, found);
        }
        ImGui::SameLine();
        if (ImGui::Button("Not now")) {
            launcher.chronicle_saves.clear();
        }
        ImGui::SameLine();
        if (ImGui::Button("Don't ask again")) {
            launcher.offer_chronicle_saves = false;
            launcher.chronicle_saves.clear();
            SaveSettings(launcher);
        }
    }
    if (!launcher.saves_note.empty()) {
        ImGui::Spacing();
        ImGui::TextWrapped("%s", launcher.saves_note.c_str());
    }
    ImGui::Spacing();
    ImGui::Spacing();
    ImGui::SeparatorText("Folders");
    const auto row = [&](const char *button, const fs::path &folder) {
        ImGui::PushID(button);
        if (ImGui::Button(button, ImVec2(ImGui::GetFontSize() * 5.0f, 0.0f))) {
            Open(launcher, folder);
        }
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", ToUtf8(folder).c_str());
        ImGui::PopID();
    };
    row("Data", launcher.data == DataState::Archive ? launcher.places.archive.parent_path() : launcher.places.data);
    row("Saves", launcher.places.save);
    row("Mods", launcher.places.packs);
    ImGui::Spacing();
    if (ImGui::Button("Copy saves from Chronicle...")) {
        SDL_ShowOpenFolderDialog(PickedSaves, &launcher, launcher.window, nullptr, false);
    }
    ImGui::SetItemTooltip("Choose Chronicle's folder, or its save folder, to copy its saves here. This game must have none yet; Chronicle's own "
                          "stay as they are.");
}

// An update being put in place restarts the launcher when it's done, which would stop a setup part way.
bool Installing(const Launcher &launcher) {
    return launcher.updater != nullptr && launcher.updater->state() == Updater::State::Installing;
}

void StartSetup(Launcher &launcher) {
    // Setting up replaces the data the export reads.
    if (launcher.exporting.state() == Export::State::Running) {
        launcher.message = "Wait for the export to finish, or stop it, on the Mods page.";
        return;
    }
    std::string error;
    if (!launcher.setup.Start(launcher.places, FromUtf8(launcher.disc), launcher.pack, error)) {
        launcher.message = error;
    }
}

// Where the disc is, and whether to pack: what a setup needs from the player.
void DiscChooser(Launcher &launcher) {
    const ImGuiStyle &style = ImGui::GetStyle();
    const float       buttons = ImGui::CalcTextSize("Disc image...").x + ImGui::CalcTextSize("Disc folder...").x + style.FramePadding.x * 4.0f +
                          style.ItemSpacing.x * 2.0f;
    if (launcher.finder.looking()) {
        ImGui::TextDisabled("Looking for your disc beside the game and in your disc drives...");
    } else if (launcher.found_discs.size() > 1) {
        ImGui::TextWrapped("Found more than one disc. Choose the one to set up from:");
        for (const std::string &found : launcher.found_discs) {
            if (ImGui::RadioButton(found.c_str(), launcher.disc == found)) {
                launcher.disc = found;
            }
        }
    }
    ImGui::SetNextItemWidth(-buttons);
    ImGui::InputTextWithHint("##disc", "Choose your disc", launcher.disc.data(), launcher.disc.size() + 1, ImGuiInputTextFlags_ReadOnly);
    ImGui::SameLine();
    if (ImGui::Button("Disc image...")) {
        static const SDL_DialogFileFilter filters[] = {{"Disc images", "iso"}, {"All files", "*"}};
        SDL_ShowOpenFileDialog(Picked, &launcher, launcher.window, filters, 2, nullptr, false);
    }
    ImGui::SameLine();
    if (ImGui::Button("Disc folder...")) {
        SDL_ShowOpenFolderDialog(Picked, &launcher, launcher.window, nullptr, false);
    }
    ImGui::Checkbox("Pack into one file", &launcher.pack);
    ImGui::SetItemTooltip("The data as one file, data.zip, which the game loads faster than thousands of files, most of all on Windows. Packing "
                          "needs as much free room again while it runs.");
}

// How a setup is going, and what it has said.
void SetupProgress(Launcher &launcher) {
    Setup     &setup = launcher.setup;
    const bool running = setup.state() == Setup::State::Running;
    ImGui::ProgressBar(setup.done(), ImVec2(-1.0f, ImGui::GetFontSize() * 1.6f),
                       std::format("{} of {}: {}", std::min(setup.stage(), Setup::kStages), Setup::kStages, setup.doing()).c_str());
    if (running) {
        // The converter says nothing between stages, some of which take minutes: something has to show it hasn't stopped.
        const int dots = static_cast<int>(SDL_GetTicks() / 400 % 4);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Working%.*s", dots, "...");
        ImGui::SameLine();
        if (ImGui::Button("Stop")) {
            setup.Stop();
        }
    } else if (setup.state() == Setup::State::Failed) {
        ImGui::PushTextWrapPos();
        ImGui::TextColored(ProblemColour(), "%s", setup.failure().c_str());
        ImGui::PopTextWrapPos();
    } else if (setup.state() == Setup::State::Stopped) {
        ImGui::TextDisabled("Stopped. Setting up again carries on from what was done.");
    }
    ImGui::BeginChild("said", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
    for (const std::string &line : setup.said()) {
        ImGui::TextDisabled("%s", line.c_str());
    }
    if (running && ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
        ImGui::SetScrollHereY(1.0f);
    }
    ImGui::EndChild();
}

constexpr const char *kDiscWords = "The game needs your own Dark Cloud disc: an image of it (.iso), or the disc itself or a copy of its files (the "
                                   "folder holding DATA.DAT and DATA.HD2). Nothing is changed on the disc, and nothing made from it leaves this "
                                   "computer.";

void SetupPage(Launcher &launcher) {
    Setup     &setup = launcher.setup;
    const bool running = setup.state() == Setup::State::Running;
    ImGui::TextWrapped("%s", kDiscWords);
    ImGui::Spacing();
    ImGui::BeginDisabled(running);
    DiscChooser(launcher);
    ImGui::Spacing();
    ImGui::BeginDisabled(launcher.disc.empty() || Installing(launcher));
    const bool there = launcher.data == DataState::Folder || launcher.data == DataState::Archive;
    if (PrimaryButton(launcher.fonts, there ? "Set up again" : "Set up")) {
        StartSetup(launcher);
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
    if (there && !running) {
        ImGui::TextWrapped("Setting up again replaces the data once the new data is whole. Saves and mods aren't touched.");
    }
    const bool packed = launcher.pack && !launcher.places.linked;
    ImGui::TextWrapped("Into %s", ToUtf8(packed ? launcher.places.archive : launcher.places.data).c_str());
    ImGui::PopStyleColor();

    if (setup.state() != Setup::State::Idle) {
        ImGui::Spacing();
        if (setup.state() == Setup::State::Done) {
            ImGui::TextUnformatted("The game is set up.");
        }
        SetupProgress(launcher);
    }
}

// The first start: the disc, the setup, then play, one step at a time and nothing else, until the game is set up.
void Wizard(Launcher &launcher) {
    static constexpr const char *kSteps[] = {"Your disc", "Setting up", "Play"};
    Setup      &setup = launcher.setup;
    const bool  running = setup.state() == Setup::State::Running;
    const bool  done = setup.state() == Setup::State::Done && Ready(launcher);
    const int   step = done ? 2 : running ? 1 : 0;
    ImGui::Spacing();
    StepMarks(launcher.fonts, kSteps, step);
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    if (step == 0) {
        Heading(launcher.fonts, "Welcome. Let's set Dark Cloud up from your disc.");
        ImGui::TextWrapped("%s It takes a few minutes, once.", kDiscWords);
        ImGui::Spacing();
        DiscChooser(launcher);
        ImGui::Spacing();
        ImGui::BeginDisabled(launcher.disc.empty() || Installing(launcher));
        if (PrimaryButton(launcher.fonts, "Set up", ImVec2(ImGui::GetFontSize() * 9.0f, ImGui::GetFontSize() * 2.2f))) {
            StartSetup(launcher);
        }
        ImGui::EndDisabled();
        if (setup.state() == Setup::State::Failed || setup.state() == Setup::State::Stopped) {
            ImGui::Spacing();
            SetupProgress(launcher);
        }
    } else if (step == 1) {
        Heading(launcher.fonts, "Setting up. This takes a few minutes.");
        ImGui::TextWrapped("From %s", launcher.disc.c_str());
        ImGui::TextDisabled("Closing the window stops it; the next setup carries on from where it got to.");
        ImGui::Spacing();
        SetupProgress(launcher);
    } else {
        Heading(launcher.fonts, "Dark Cloud is set up.");
        ImGui::TextWrapped("Saves, mods and the game's data are in the folders on the Play page.");
        ImGui::Spacing();
        if (PrimaryButton(launcher.fonts, "Play", ImVec2(ImGui::GetFontSize() * 9.0f, ImGui::GetFontSize() * 2.6f))) {
            Play(launcher);
        }
        ImGui::Spacing();
        if (ImGui::Button("Show the launcher")) {
            launcher.wizard = false;
            launcher.page_chosen = false;
        }
    }
}

void ModsPage(Launcher &launcher) {
    PackList &list = launcher.packs;
    ImGui::TextWrapped("Packs that are on load in this order: where two change the same thing, the lower one wins. The game reads this when it starts.");
    if (!list.problem.empty()) {
        ImGui::TextColored(ProblemColour(), "%s", list.problem.c_str());
    } else if (list.defaults) {
        ImGui::TextDisabled("These are the game's own choices. Once you save, yours are kept instead.");
    }
    if (list.packs.empty()) {
        ImGui::Spacing();
        ImGui::TextDisabled("No packs yet. A pack is a folder in the Mods folder.");
    } else if (ImGui::BeginTable("packs", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("On", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Pack", ImGuiTableColumnFlags_WidthStretch, 3.0f);
        ImGui::TableSetupColumn("Version", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("By", ImGuiTableColumnFlags_WidthStretch, 1.5f);
        ImGui::TableSetupColumn("Order", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableHeadersRow();
        for (std::size_t i = 0; i < list.packs.size(); i++) {
            Pack &pack = list.packs[i];
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            launcher.packs_changed |= ImGui::Checkbox("##on", &pack.on);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(pack.name.c_str());
            if (pack.missing) {
                ImGui::SameLine();
                ImGui::TextColored(ProblemColour(), "(missing)");
            } else if (pack.shipped) {
                ImGui::SameLine();
                ImGui::TextDisabled(pack.player ? "(your copy of one the game has)" : "(comes with the game)");
            }
            if (!pack.description.empty() && ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", pack.description.c_str());
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(pack.version.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(pack.author.c_str());
            ImGui::TableNextColumn();
            // Only those on have an order: moving one past the last one on isn't a place in it.
            const bool can_up = pack.on && i > 0;
            const bool can_down = pack.on && i + 1 < list.packs.size() && list.packs[i + 1].on;
            ImGui::BeginDisabled(!can_up);
            if (ImGui::ArrowButton("##up", ImGuiDir_Up)) {
                std::swap(list.packs[i], list.packs[i - 1]);
                launcher.packs_changed = true;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(!can_down);
            if (ImGui::ArrowButton("##down", ImGuiDir_Down)) {
                std::swap(list.packs[i], list.packs[i + 1]);
                launcher.packs_changed = true;
            }
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    // A pack switched on joins the end of the order, one switched off leaves it: those on stay first.
    std::ranges::stable_partition(list.packs, [](const Pack &pack) { return pack.on; });
    ImGui::Spacing();
    ImGui::BeginDisabled(!launcher.packs_changed);
    if (ImGui::Button("Save")) {
        std::string error;
        if (WritePacks(launcher.places, list.packs, error)) {
            list.defaults = false;
            launcher.packs_changed = false;
            launcher.packs_saved = "Saved.";
        } else {
            launcher.message = error;
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Undo")) {
        Refresh(launcher);
    }
    ImGui::EndDisabled();
    if (!launcher.packs_saved.empty() && !launcher.packs_changed) {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", launcher.packs_saved.c_str());
    }
    ImGui::SameLine();
    if (ImGui::Button("Mods folder")) {
        Open(launcher, launcher.places.packs);
    }

    // At the bottom and folded away: it's for making mods, not for using them.
    ImGui::Spacing();
    ImGui::Spacing();
    ImGui::Spacing();
    // A plain fold, its label dimmed, rather than a header that draws the eye.
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    const bool open = ImGui::TreeNode("For mod makers");
    ImGui::PopStyleColor();
    if (open) {
        ImGui::TextWrapped("Exports the game's textures as PNG files, with its models, or each model as a .glb file for Blender, its textures in it, "
                           "into a new folder, to make mods from. Using mods doesn't need this.");
        Export &exporting = launcher.exporting;
        if (exporting.state() == Export::State::Running) {
            ImGui::ProgressBar(exporting.progress(), ImVec2(-1.0f, 0.0f),
                               exporting.kind() == Export::Kind::Models ? "Exporting models" : "Exporting textures");
            if (ImGui::Button("Stop##export")) {
                exporting.Stop();
            }
        } else {
            const bool ready = launcher.data == DataState::Folder || launcher.data == DataState::Archive;
            ImGui::BeginDisabled(!ready || launcher.setup.state() == Setup::State::Running);
            if (ImGui::Button("Export textures...")) {
                SDL_ShowOpenFolderDialog(PickedTextureExport, &launcher, launcher.window, nullptr, false);
            }
            ImGui::SameLine();
            if (ImGui::Button("Export models...")) {
                SDL_ShowOpenFolderDialog(PickedModelExport, &launcher, launcher.window, nullptr, false);
            }
            ImGui::EndDisabled();
            if (!ready) {
                ImGui::SameLine();
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("Set the game up first.");
            }
            if (!exporting.words().empty()) {
                if (exporting.state() == Export::State::Failed) {
                    ImGui::PushTextWrapPos();
                    ImGui::TextColored(ProblemColour(), "%s", exporting.words().c_str());
                    ImGui::PopTextWrapPos();
                } else {
                    ImGui::TextWrapped("%s", exporting.words().c_str());
                }
            }
        }
        ImGui::TreePop();
    }
}

// The launcher's own settings, beside the game's in the save folder.
fs::path SettingsFile(const Launcher &launcher) {
    return launcher.places.save / "launcher.json";
}

void LoadSettings(Launcher &launcher) {
    std::ifstream        stream(SettingsFile(launcher));
    const nlohmann::json settings = nlohmann::json::parse(stream, nullptr, false);
    if (const auto found = settings.is_object() ? settings.find("check_for_updates") : settings.end(); found != settings.end() &&
                                                                                                           found->is_boolean()) {
        launcher.check_updates = found->get<bool>();
    }
    if (const auto found = settings.is_object() ? settings.find("offer_chronicle_saves") : settings.end(); found != settings.end() &&
                                                                                                                found->is_boolean()) {
        launcher.offer_chronicle_saves = found->get<bool>();
    }
    if (const auto found = settings.is_object() ? settings.find("update_channel") : settings.end(); found != settings.end() && found->is_string()) {
        launcher.channel = ParseChannel(found->get<std::string>());
    }
}

Channel FollowedChannel(const Launcher &launcher) {
    return launcher.channel.value_or(DefaultChannel());
}

void SaveSettings(Launcher &launcher) {
    std::error_code error;
    fs::create_directories(launcher.places.save, error);
    // What's there is kept, so that an older launcher saving leaves a newer one's settings be.
    nlohmann::json settings;
    {
        std::ifstream old(SettingsFile(launcher));
        settings = nlohmann::json::parse(old, nullptr, false);
    }
    if (!settings.is_object()) {
        settings = nlohmann::json::object();
    }
    settings["check_for_updates"] = launcher.check_updates;
    settings["offer_chronicle_saves"] = launcher.offer_chronicle_saves;
    // Only once picked: a channel never picked follows the build, whichever is installed later.
    if (launcher.channel) {
        settings["update_channel"] = ChannelName(*launcher.channel);
    }
    std::ofstream stream(SettingsFile(launcher), std::ios::trunc);
    stream << settings.dump(2) << '\n';
    if (!stream) {
        launcher.message = "Can't save the launcher's settings in " + ToUtf8(SettingsFile(launcher)) + ".";
    }
}

void UpdatesPage(Launcher &launcher) {
    Updater          &updater = *launcher.updater;
    const std::string version = LauncherVersion();
    using State = Updater::State;
    if (updater.state() == State::Unsupported) {
        ImGui::TextWrapped("%s", updater.why_unsupported().c_str());
        return;
    }
    ImGui::TextDisabled("This is version %s.", version.c_str());
    if (ImGui::Checkbox("Look for updates when the launcher opens", &launcher.check_updates)) {
        SaveSettings(launcher);
    }
    ImGui::SetItemTooltip("Asks GitHub, where the releases are, once each time the launcher opens. Nothing is installed without you.");
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Follow");
    ImGui::SameLine();
    // Not while a release is on its way in: it was found on the channel before.
    ImGui::BeginDisabled(updater.busy() || updater.state() == State::Ready || updater.state() == State::Done);
    int channel = FollowedChannel(launcher) == Channel::Nightly ? 1 : 0;
    bool changed = ImGui::RadioButton("Stable releases", &channel, 0);
    ImGui::SetItemTooltip("Finished versions, tested before they're published.");
    ImGui::SameLine();
    changed |= ImGui::RadioButton("Nightly builds", &channel, 1);
    ImGui::SetItemTooltip("The newest work, built each day it changes, and any beta or release candidate. Less tested.");
    ImGui::EndDisabled();
    if (changed) {
        launcher.channel = channel == 1 ? Channel::Nightly : Channel::Stable;
        SaveSettings(launcher);
        updater.Check(*launcher.channel);
    }
    if (FollowedChannel(launcher) == Channel::Stable && DefaultChannel() == Channel::Nightly) {
        ImGui::TextDisabled("This is a nightly build: it stays until a stable release is newer.");
    }
    ImGui::Spacing();
    const Release &release = updater.release();
    switch (updater.state()) {
        case State::Unsupported:
        case State::Idle:
            break;
        case State::Checking:
            ImGui::TextDisabled("Looking for an update...");
            break;
        case State::UpToDate:
            ImGui::TextWrapped("%s", updater.note().empty() ? "This is the newest version." : updater.note().c_str());
            break;
        case State::Available:
        case State::Downloading:
        case State::Ready:
        case State::Installing:
            Heading(launcher.fonts, std::format("Version {} is out.", release.name).c_str());
            if (updater.state() == State::Available) {
                if (PrimaryButton(launcher.fonts, "Download")) {
                    updater.Download();
                }
                ImGui::SameLine();
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("%.0f MB", static_cast<double>(release.asset_size) / 1e6);
            } else if (updater.state() == State::Ready) {
                // Restarting would stop a setup part way through a stage.
                ImGui::BeginDisabled(launcher.setup.state() == Setup::State::Running);
                if (PrimaryButton(launcher.fonts, "Install and restart")) {
                    updater.Install();
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("Close the game first. Your data, saves and mods stay as they are.");
            } else {
                ImGui::ProgressBar(updater.progress(), ImVec2(-1.0f, 0.0f),
                                   updater.state() == State::Downloading ? "Downloading" : "Installing");
                if (updater.state() == State::Downloading && ImGui::Button("Stop")) {
                    updater.Stop();
                }
            }
            if (!updater.note().empty() && updater.state() == State::Ready) {
                ImGui::TextDisabled("%s", updater.note().c_str());
            }
            if (!release.notes.empty()) {
                ImGui::SeparatorText("What's new");
                ImGui::BeginChild("notes", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
                ImGui::PushTextWrapPos();
                ImGui::TextUnformatted(release.notes.c_str());
                ImGui::PopTextWrapPos();
                ImGui::EndChild();
            }
            return;
        case State::Done:
            ImGui::TextUnformatted("Installed. The launcher is starting again.");
            return;
        case State::Failed:
            ImGui::PushTextWrapPos();
            ImGui::TextColored(ProblemColour(), "%s", updater.failure().c_str());
            ImGui::PopTextWrapPos();
            break;
    }
    ImGui::BeginDisabled(updater.busy());
    if (ImGui::Button("Look now")) {
        updater.Check(FollowedChannel(launcher));
    }
    ImGui::EndDisabled();
}

void Frame(Launcher &launcher) {
    if (launcher.playing != nullptr && SDL_WaitProcess(launcher.playing, false, nullptr)) {
        SDL_DestroyProcess(launcher.playing);
        launcher.playing = nullptr;
        launcher.quit = true;
    }
    {
        SDL_LockMutex(launcher.picked_lock);
        if (!launcher.picked.empty()) {
            launcher.disc = std::move(launcher.picked);
            launcher.picked.clear();
        }
        if (!launcher.picked_export.empty()) {
            const fs::path into = FromUtf8(launcher.picked_export);
            launcher.picked_export.clear();
            // A setup started while the folder was being chosen would replace the data the export reads.
            if (launcher.setup.state() == Setup::State::Running) {
                launcher.message = "Wait for the setup to finish, then export.";
            } else {
                const fs::path data = launcher.data == DataState::Archive ? launcher.places.archive : launcher.places.data;
                std::string    error;
                if (!launcher.exporting.Start(launcher.picked_kind, data, into, error)) {
                    launcher.message = error;
                }
            }
        }
        if (!launcher.picked_saves.empty()) {
            const fs::path picked = FromUtf8(launcher.picked_saves);
            launcher.picked_saves.clear();
            SDL_UnlockMutex(launcher.picked_lock);
            if (const std::optional<ChronicleSaves> saves = ChronicleSavesIn(picked)) {
                CopySaves(launcher, *saves);
            } else {
                launcher.message = "No saves in " + ToUtf8(picked) + ": choose Chronicle's folder, or the save folder in it.";
            }
            SDL_LockMutex(launcher.picked_lock);
        }
        SDL_UnlockMutex(launcher.picked_lock);
    }
    launcher.updater->Poll();
    if (launcher.updater->state() == Updater::State::Done && !launcher.quit) {
        std::string error;
        if (RestartLauncher(launcher.places.launcher, error)) {
            launcher.quit = true;
        } else {
            launcher.message = "Installed, but the launcher didn't start again: " + error + " Start it yourself.";
        }
    }
    const Setup::State before = launcher.setup.state();
    launcher.setup.Poll();
    launcher.exporting.Poll();
    if (before == Setup::State::Running && launcher.setup.state() != Setup::State::Running) {
        Refresh(launcher);
    }
    if (!launcher.finder_heard && launcher.finder.done()) {
        launcher.finder_heard = true;
        for (const fs::path &found : launcher.finder.found()) {
            launcher.found_discs.push_back(ToUtf8(found));
        }
        // Unless the player has chosen a disc meanwhile: one found is theirs, and a first start sets up from it at once (the owner,
        // 2026-11-29), where Stop is if it's the wrong one. Several, and they choose.
        if (launcher.disc.empty() && launcher.found_discs.size() == 1) {
            launcher.disc = launcher.found_discs.front();
            if (launcher.wizard && launcher.setup.state() == Setup::State::Idle && !Installing(launcher) &&
                SDL_getenv("NOKTUS_LAUNCHER_SHOT") == nullptr) {
                StartSetup(launcher);
            }
        }
    }
    Page first = Ready(launcher) ? Page::Play : Page::Setup;
    if (const char *asked = SDL_getenv("NOKTUS_LAUNCHER_PAGE")) {
        const std::string_view name = asked;
        first = name == "mods"      ? Page::Mods
                : name == "setup"   ? Page::Setup
                : name == "play"    ? Page::Play
                : name == "updates" ? Page::Updates
                                    : first;
    }

    const ImGuiViewport *viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::Begin("launcher", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    DrawHeader(launcher.fonts, launcher.wizard ? "Setting the game up" : DataWords(launcher.data));
    if (!launcher.message.empty()) {
        ImGui::PushTextWrapPos(ImGui::GetContentRegionMax().x - ImGui::GetFontSize() * 3.0f);
        ImGui::TextColored(ProblemColour(), "%s", launcher.message.c_str());
        ImGui::PopTextWrapPos();
        ImGui::SameLine();
        if (ImGui::SmallButton("OK")) {
            launcher.message.clear();
        }
    }
    if (launcher.wizard) {
        Wizard(launcher);
    } else if (ImGui::BeginTabBar("pages")) {
        const auto tab = [&](const char *name, Page page, void (*draw)(Launcher &)) {
            const bool choose = !launcher.page_chosen && page == first;
            if (ImGui::BeginTabItem(name, nullptr, choose ? ImGuiTabItemFlags_SetSelected : 0)) {
                draw(launcher);
                ImGui::EndTabItem();
            }
        };
        tab("Play", Page::Play, PlayPage);
        tab("Setup", Page::Setup, SetupPage);
        tab("Mods", Page::Mods, ModsPage);
        // Named for what's waiting, so an update found as the launcher opens is seen without opening the page.
        const bool waiting = launcher.updater->state() == Updater::State::Available || launcher.updater->state() == Updater::State::Ready;
        tab(waiting ? "Updates (new)###updates" : "Updates###updates", Page::Updates, UpdatesPage);
        launcher.page_chosen = true;
        ImGui::EndTabBar();
    }
    ImGui::End();
}

// --setup <disc> [--folder]: the same setup with no window, its stages and the converter's lines on the console, for scripts and tests; with
// --folder, the data stays a folder rather than being packed. Its status is 0 once the data is in place.
int SetupFromConsole(const char *disc, bool pack) {
    const Places places = FindPlaces();
    Setup        setup;
    std::string  error;
    if (!setup.Start(places, FromUtf8(disc), pack, error)) {
        std::fprintf(stderr, "launcher: %s\n", error.c_str());
        return 1;
    }
    std::printf("setting up %s from %s\n", ToUtf8(places.data).c_str(), disc);
    int         stage = 0;
    std::size_t printed = 0;
    while (setup.state() == Setup::State::Running) {
        SDL_Delay(100);
        setup.Poll();
        // Only the last few hundred lines are kept, so what's new is counted from the end.
        const auto       &said = setup.said();
        const std::size_t fresh = std::min(setup.heard() - printed, said.size());
        for (std::size_t i = said.size() - fresh; i < said.size(); i++) {
            std::printf("  %s\n", said[i].c_str());
        }
        printed = setup.heard();
        if (setup.stage() != stage) {
            stage = setup.stage();
            std::printf("%d of %d: %s\n", stage, Setup::kStages, setup.doing().c_str());
        }
        std::fflush(stdout);
    }
    if (setup.state() != Setup::State::Done) {
        std::fprintf(stderr, "launcher: %s\n", setup.failure().c_str());
        return 1;
    }
    std::printf("set up\n");
    return 0;
}

int Run() {
#if defined(__linux__)
    // On a Wayland desktop the launcher draws through XWayland for now: on SteamOS's scaled Wayland desktop (a Steam Machine) it drew
    // in a corner and took no clicks, which X11 fixes (docs/KNOWN_BUGS.md). Wayland is the fallback where there's no X server, and
    // the player's own SDL_VIDEO_DRIVER still wins (a hint at normal priority yields to the environment). The game it starts is
    // untouched: a hint isn't inherited.
    if (SDL_getenv("WAYLAND_DISPLAY") != nullptr && SDL_getenv("DISPLAY") != nullptr) {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "x11,wayland");
    }
#endif
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "launcher: %s\n", SDL_GetError());
        return 1;
    }
    std::fprintf(stderr, "launcher: drawn through %s\n", SDL_GetCurrentVideoDriver());
    Launcher launcher;
    launcher.picked_lock = SDL_CreateMutex();
    launcher.places = FindPlaces();
    Refresh(launcher);

    const float scale = std::max(1.0f, SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay()));
    launcher.window = SDL_CreateWindow("Noktus Nimbus Launcher", static_cast<int>(kWidth * scale), static_cast<int>(kHeight * scale), SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    SDL_Renderer *renderer = launcher.window != nullptr ? SDL_CreateRenderer(launcher.window, nullptr) : nullptr;
    if (renderer == nullptr) {
        std::fprintf(stderr, "launcher: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_SetRenderVSync(renderer, 1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    // Chronicle ships its title font beside the game; Noktus has none of its own to give the game's name.
    launcher.fonts = ApplyLook(scale, launcher.places.folder / "assets" / "fonts" / "ChronicleTitle-Bold.ttf");
    launcher.wizard = launcher.data == DataState::Missing || launcher.data == DataState::Unfinished;
    launcher.updater = std::make_unique<Updater>(launcher.places.folder);
    LoadSettings(launcher);
    if (launcher.offer_chronicle_saves && CountSaves(launcher.places.save) == 0) {
        launcher.chronicle_saves = FindChronicleSaves(launcher.places.save);
    }
    if (launcher.check_updates && launcher.updater->state() != Updater::State::Unsupported && SDL_getenv("NOKTUS_LAUNCHER_SHOT") == nullptr) {
        launcher.updater->Check(FollowedChannel(launcher));
    }
    if (const char *wizard = SDL_getenv("NOKTUS_LAUNCHER_WIZARD")) {
        launcher.wizard = std::string_view(wizard) == "1";
    }
    if (!Ready(launcher)) {
        launcher.finder.Start(launcher.places);
    }
    ImGui_ImplSDL3_InitForSDLRenderer(launcher.window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);

    // A test hook: NOKTUS_LAUNCHER_SHOT=<file.bmp> writes the window's own picture after a few frames and closes it, so the launcher can be
    // looked at without capturing anyone's desktop. NOKTUS_LAUNCHER_PAGE=play, setup or mods picks the page.
    // NOKTUS_LAUNCHER_WIZARD=1 or 0 shows the first start's steps or not, whatever the data.
    const char *shot = SDL_getenv("NOKTUS_LAUNCHER_SHOT");
    int         frames = 0;
    while (!launcher.quit) {
        SDL_Event event;
        // Nothing moves on its own but a setup, so the window sleeps until something happens, or a moment while one runs.
        const bool moving = launcher.setup.state() == Setup::State::Running || launcher.updater->busy() ||
                            launcher.exporting.state() == Export::State::Running || launcher.finder.looking();
        if (SDL_WaitEventTimeout(&event, shot != nullptr ? 1 : moving ? 100 : 500)) {
            do {
                ImGui_ImplSDL3_ProcessEvent(&event);
                if (event.type == SDL_EVENT_QUIT ||
                    (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(launcher.window))) {
                    launcher.quit = true;
                }
                if (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
                    // The player may have added a pack or set the data up by hand meanwhile.
                    if (!launcher.packs_changed && launcher.setup.state() != Setup::State::Running) {
                        Refresh(launcher);
                    }
                }
            } while (SDL_PollEvent(&event));
        }
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        Frame(launcher);
        ImGui::Render();
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        if (shot != nullptr && ++frames == 4) {
            if (SDL_Surface *picture = SDL_RenderReadPixels(renderer, nullptr)) {
                SDL_SaveBMP(picture, shot);
                SDL_DestroySurface(picture);
            }
            launcher.quit = true;
        }
        SDL_RenderPresent(renderer);
    }

    // A setup still running is stopped: closing the window is how the player says no.
    launcher.setup.Stop();
    launcher.updater->Stop();
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(launcher.window);
    SDL_DestroyMutex(launcher.picked_lock);
    SDL_Quit();
    return 0;
}

} // namespace

} // namespace noktus::launcher

int main(int argc, char **argv) {
    // What an update left behind: the old files it replaced, which a running launcher on Windows couldn't delete.
    noktus::launcher::TidyAfterUpdate(noktus::launcher::LauncherFolder());
    if (const std::optional<int> status = noktus::launcher::UpdateFromConsole(argc, argv)) {
        return *status;
    }
    if ((argc == 3 || (argc == 4 && std::string_view(argv[3]) == "--folder")) && std::string_view(argv[1]) == "--setup") {
        return noktus::launcher::SetupFromConsole(argv[2], argc == 3);
    }
    return noktus::launcher::Run();
}
