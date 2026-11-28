#pragma once

// Sony's sound formats, the PS2 sound library's own, published for Noktus's audio engine: an HD/BD bank becomes bank.json and a WAV of each
// of its samples, an SQ sequence becomes a sequence document.
//
// Both are runs of chunks. A chunk starts "SCEI" and its four-letter name, stored back to front as little-endian words ("IECS", "igaV"),
// then its size in bytes. A table chunk (Prog, Sset, Smpl, Vagi, Midi) holds, at byte 12, its last entry's number (0xFFFFFFFF for none),
// then from byte 16 where each entry starts within the chunk (0xFFFFFFFF for one left out).
//
// The published paths are those the game's data has always had, from Kazarov's sound converter, which the game's documents and datapacks
// name: a key's bytes other than letters, digits, '.', '_', '-' and '/' are written %xx, and "<pack>.snd/<member>" is published under
// "<pack>.sound/".

#include <span>
#include <filesystem>
#include <string>
#include <string_view>

namespace noktus::convert {

/**
 * Publishes the bank in `hd` (its header) and `bd` (its sample data) into `data` as `<key's stem>.sound/bank.json` and
 * `<key's stem>.sound/samples/<n>.wav`, one 16-bit mono WAV for each of the bank's samples. Returns the bank document's path in the data.
 */
std::string PublishBank(const std::filesystem::path &data, std::string_view key, std::span<const unsigned char> hd, std::span<const unsigned char> bd);

/** Publishes the sequence `sq`, keyed `<pack>.snd/<member>`, into `data` as `<pack>.sound/sequences/<member's stem>.json`. Returns its path. */
std::string PublishSequence(const std::filesystem::path &data, std::string_view key, std::span<const unsigned char> sq);

/** Writes beside and moves over, so a stopped run never leaves half a file the game would trust. */
void PublishFile(const std::filesystem::path &path, std::span<const unsigned char> bytes);

} // namespace noktus::convert
