#pragma once

// Which converter made a data folder or archive: a small document at its root, written last, which the launcher and the game read to tell
// data an older converter made, which a newer game may not understand, from data that's current.

#include <filesystem>
#include <optional>
#include <span>

namespace noktus::convert {

/**
 * The data's layout, as this converter makes it. Raised whenever what the converter writes changes in a way the game must know of: a
 * document's shape, a file's place, a format. 1 is the first layout Noktus's converter wrote (2026-11-28), the same as dcdata's, which writes
 * no version. 2 (2026-11-30): the models' glTF drawn as the game draws them (welded triangles, skinned meshes in the model's space), their
 * sidecars without what rebuilding the disc's bytes needed. 3 (2026-12-05, route C): the disc's model files replaced by handles naming them
 * (model_handles.hpp), the game reading every model from its converted documents; surface detail's maps with them.
 */
constexpr int kDataVersion = 3;

/**
 * The syntax of the profiles' commands the game renders back into a configuration's text (route C, C6), marked on each profile and cloth
 * (`syntax`): raised whenever what the converter keeps of a command changes, so the game reads the text of data an older converter made.
 * 1 (2026-12-05): the arguments as the game's parser read them, KEY's frames unclamped, rewritten references keeping the game's text.
 */
constexpr int kProfileSyntax = 1;

/** The document's name at the data's root, as the game reads it. */
constexpr const char *kDataVersionName = "data_version.json";

/** What data without the document is: dcdata's, whose layout is the first. Such data is out of date once kDataVersion moves past it. */
constexpr int kUnmarkedDataVersion = 1;

/** Writes the document into `data`, saying it is of kDataVersion. */
void WriteDataVersion(const std::filesystem::path &data);

/** The version a document says, or nothing if it isn't one. */
std::optional<int> DataVersionIn(std::span<const unsigned char> document);

/**
 * The version the data says, from `archive` if that file is there, as the game reads an archive before any folder, else from `folder`;
 * nothing if it doesn't say or can't be read. A version document is a few lines, so a larger one is taken as none.
 */
std::optional<int> ReadDataVersion(const std::filesystem::path &folder, const std::filesystem::path &archive);

} // namespace noktus::convert
