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
 * no version.
 */
constexpr int kDataVersion = 1;

/** The document's name at the data's root, as the game reads it. */
constexpr const char *kDataVersionName = "data_version.json";

/** Writes the document into `data`, saying it is of kDataVersion. */
void WriteDataVersion(const std::filesystem::path &data);

/** The version a document says, or nothing if it isn't one. */
std::optional<int> DataVersionIn(std::span<const unsigned char> document);

} // namespace noktus::convert
