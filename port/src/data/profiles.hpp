#pragma once

/**
 * @file
 * Route C's configurations (Chronicle roadmap/ROUTE_C_M4.md, C6): a character's configuration, cloth or texture animation as its converted
 * profile holds it (what modders edit), rendered back into the script's own syntax for the game's own parser to read, so every quirk of
 * that parser stays the game's. A command's arguments are written as the parser reads them: numbers as the shortest text that reads back
 * the same, strings quoted, a file the profile refers to by its name in the configuration's pack (or, where the reference can't be
 * followed, the game's own text the converter kept), an argument the game rejected as a word it rejects too; KEY's name, which the game
 * only ever saw in a comment, is left out; a negative int as the text would have it, which most of the parsers reject. A profile that
 * can't be written so (a string that isn't ASCII, as the game reads Shift-JIS, or holds a space, comma or quote, which end its word, or
 * a comment's start) or that an older converter wrote (its `syntax` not this one's, noktus::convert::kProfileSyntax) isn't rendered,
 * said once on stderr, and the game reads its configuration's own text.
 */

#include <optional>
#include <string>
#include <string_view>

#include "data/model_index.hpp"

namespace dc::data::profiles {

/** The text the loaded configuration or cloth at `text` renders to from its profile, if the data has one for these very bytes (their size
 * and CRC-32 those converted). Read once a source a data generation. */
std::optional<std::string> Render(const void *text);

/** The text `entry`'s profile renders to from `document`, the JSON its bundle names (for tests; Render reads the document itself). */
std::optional<std::string> RenderDocument(std::string_view document, const model_index::Entry &entry);

/** Whether the game reads configurations from their profiles: unless DC_ROUTE_C=0. */
bool On();

} // namespace dc::data::profiles
