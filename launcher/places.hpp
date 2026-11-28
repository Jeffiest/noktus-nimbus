#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace noktus::launcher {

/** Where the game keeps what the launcher looks after, found by the game's own rules so the two always agree. */
struct Places {
    std::filesystem::path folder;        /**< The launcher's own folder, which the game's executable shares. */
    std::filesystem::path game;          /**< The game's executable. */
    std::filesystem::path launcher;      /**< The launcher's own executable. */
    std::filesystem::path data;          /**< The game's data, a folder or data.zip beside where the folder would be. */
    bool                  linked = false; /**< The data folder is a link to another place, where `data` leads. */
    std::filesystem::path archive;       /**< data.zip where the game looks for it: beside the data's place, a link's own if it's linked. */
    std::filesystem::path save;          /**< Saves and settings. */
    std::filesystem::path packs;         /**< The player's datapacks, beside the data. */
    std::filesystem::path shipped_packs; /**< The packs that come with the game, beside it. */
};

/**
 * The game's places, as the game finds them from the same working folder: DC_DATA and DC_SAVE first; then data/ in the working folder or
 * beside the game, with a data.zip beside it or as a folder; then the player's own data folder (LOCALAPPDATA on Windows, XDG_DATA_HOME or
 * ~/.local/share elsewhere, under chronicle/). Saves go to a save/ found the same way, beside a local data/, or the player's own folder.
 */
Places FindPlaces();

/** Places::folder alone, found without making anything: FindPlaces makes the save folder where the game would, as the game does. */
std::filesystem::path LauncherFolder();

enum class DataState {
    Missing,    /**< Nothing there. */
    Unfinished, /**< Only what an interrupted setup left beside it. */
    Folder,     /**< A data folder with files in it. */
    Archive,    /**< data.zip beside the data folder's place. */
};

DataState Examine(const Places &places);

/** The data's layout (convert/data_version.hpp), from its folder or data.zip, dcdata's if it doesn't say; nothing if there's no data. */
std::optional<int> DataVersionOf(const Places &places, DataState state);

/** Where a setup builds the data before it's moved into place, so an interrupted one never looks finished. */
std::filesystem::path Unfinished(const std::filesystem::path &data);

/** The gameplay documents the game ships beside it, which a setup puts in the data. */
std::filesystem::path GameplayDocuments(const Places &places);

std::filesystem::path FromUtf8(std::string_view text);
std::string           ToUtf8(const std::filesystem::path &path);

} // namespace noktus::launcher
