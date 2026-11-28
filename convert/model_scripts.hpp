#pragma once

// What the model stage reads in the game's text and compiled scripts.
//
// A character's configuration (.cfg) and cloth file (.clo) are read as the game's own readers read them (ReadInfo, the texture animator's
// tags, InitCloth), into typed commands; strings are Shift-JIS, decoded to UTF-8. Which models a configuration names with which motions,
// and the actions its KEY lines cut the motions into, come from these.
//
// A compiled script (.stb, "STB"/"SB2") is a table of functions of 12-byte instructions. The model stage looks in them for the event
// calls that load a character or a motion pack into an actor, which decide what models a motion of another pack is published into.

#include <cstdint>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace noktus::convert {

/**
 * A configuration's or cloth file's commands as {"commands":[{"command","args":[...]}]}, each argument {"type":"int"|"float"|"string"|
 * "none"|"invalid", "value"}; a string that doesn't decode and encode back to its bytes also keeps them ("game_bytes", in hex). None for
 * a file the game doesn't read so: a .cfg naming neither a model nor a motion, or any other kind.
 */
std::optional<nlohmann::json> ReadProfile(std::string_view alias, std::span<const unsigned char> data);

/** Whether the bytes are a whole compiled script, every string it pushes ending inside it. */
bool IsCompiledScript(std::span<const unsigned char> bytes);

/** A constant character or motion pack loaded into an event actor by a script. */
struct ActorLoad {
    std::size_t  function = 0;    /**< Where the calling function's first instruction is. */
    std::size_t  instruction = 0; /**< Where the call is. */
    bool         motion = false;  /**< A motion pack (_LOAD_MOTION), not a character (_LOAD_CHARA). */
    std::string  path;            /**< As the script names it, lower case with forward slashes. */
    std::int32_t actor = 0;
    std::optional<std::int32_t> global; /**< The global slot the actor was read from, if it was. */
};

/** The loads whose pack and actor are constants (an actor read from a slot only ever set to constants gives one load each). */
std::vector<ActorLoad> ActorLoads(std::span<const unsigned char> script);
/** Every ASCII string the script pushes, normalized as a resource path. */
std::set<std::string> StringLiterals(std::span<const unsigned char> script);

} // namespace noktus::convert
