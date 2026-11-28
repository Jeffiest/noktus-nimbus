#pragma once

// The gameplay documents: the game's tables (items, fishing, the dungeons' rules and loot, quests) as JSON, which the game reads from its data
// so that datapacks can override them. They're the game's own, shipped beside it in assets/gameplay/, not made from the disc; this stage
// puts them in the data, and takes away any a newer game no longer has.

#include <cstddef>
#include <filesystem>

#include "raw.hpp"

namespace noktus::convert {

/** Writes every JSON document under `shipped` into `data`/gameplay/, and removes JSON there `shipped` doesn't have. Returns how many it wrote. */
std::size_t PublishGameplay(const std::filesystem::path &shipped, const std::filesystem::path &data, const Report &report);

} // namespace noktus::convert
