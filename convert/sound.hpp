#pragma once

// The sound stage: the game's sound packs published for Noktus's audio engine, beside the originals, which the game still reads too.
//
// A .snd pack holds banks (an .hd header with its .bd samples), sequences (.sq), load lists (.txt) and their settings (.cfg); the title's
// and the opening's .pak hold their sound the same way, beside their pictures. Each pack gets `<pack>.sound.json`, which says for each load
// list what each member it loads was published as. Each distinct bank is published once under sound/banks/, since the same one sits in
// many packs; a pack's sequences go under `<pack>.sound/sequences/`. The global volume tables, sound/tbl/sqtbl.txt and setbl.txt, are
// published as sqtbl.json and setbl.json beside them.

#include <cstddef>
#include <filesystem>

#include "raw.hpp"

namespace noktus::convert {

/**
 * Publishes the sound in the raw files in `data`, as the game reads it. Reports progress by pack through Report::progress. Returns how
 * many packs were published; a Failure says what went wrong.
 */
std::size_t PublishSound(const std::filesystem::path &data, const Report &report);

} // namespace noktus::convert
