#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "platform/vfs.hpp"

/**
 * Datapacks (docs/ITEM_FRAMEWORK.md): folders in datapacks/ beside the data folder holding files at the
 * paths they replace. datapacks/datapacks.json lists the active ones, {"schema_version": 1,
 * "load_order": [...]}, later packs winning. A listed pack the player's datapacks/ lacks is looked for
 * among the packs the game ships. A pack's copies.json ({"schema_version": 1, "kind": "copies", "copies": {"file": ["other path", ...]}})
 * has a file of its own found at other paths too (the same picture's copies in other folders), unless it holds files there itself.
 */
namespace dc::platform::datapacks {

/**
 * Where the packs the game ships are: assets/datapacks beside the executable.
 */
std::filesystem::path ShippedDirectory();

/**
 * Loads datapacks/datapacks.json beside data_root, a listed pack from that datapacks/ or else from
 * shipped. Until a player writes one, shipped's own datapacks.json says which packs are on: the game's
 * defaults. A bad configuration disables every pack and a listed pack found in neither is skipped, each
 * with a diagnostic.
 */
void Load(const std::filesystem::path &data_root, const std::filesystem::path &shipped = ShippedDirectory());

/**
 * Forgets every pack.
 */
void Clear();

/**
 * Every pack file at a relative data path, ignoring ASCII case, highest priority first; empty for a
 * path no pack holds or one that is not a safe relative path. Only the files a pack held when it
 * loaded are found.
 */
std::vector<vfs::Ref> Find(std::string_view relative);

/**
 * The highest-priority pack's file at the first of `alternatives` it holds (relative data paths, ignoring ASCII case): a higher pack's file
 * wins over a lower one's whichever alternative each holds. Null when no pack holds any; an unsafe path is never found.
 */
vfs::Ref FindFirst(std::span<const std::string> alternatives);

/**
 * The names of the files directly in a relative directory across every pack, ignoring ASCII case, in
 * name order; empty when no pack has the directory or it is not a safe relative path.
 */
std::vector<std::string> Members(std::string_view directory);

/**
 * Whether any pack holds a file ending in `extension` (ASCII case ignored, ".glb" with its dot): a walk of every pack's files, for asking
 * once whether a kind of file is worth looking for at all.
 */
bool HoldsAny(std::string_view extension);

/**
 * The pack a file came from, as the log names its folder; empty for a file of the data's own. file is as the log names it
 * (vfs::Ref::Display): two files of one pack are its own changes, not two packs' conflict.
 */
std::string PackOf(std::string_view file);

/** How many times the packs have been loaded or forgotten: what a reader keeps from them is stale once this has moved. */
std::uint64_t Generation();

} // namespace dc::platform::datapacks
