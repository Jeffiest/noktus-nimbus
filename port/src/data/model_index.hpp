#pragma once

/**
 * @file
 * Route C's names (Chronicle roadmap/ROUTE_C_M4.md, C1): the disc's model files the game loads, known by the names the converter gave them,
 * so their loaders can read the converted documents instead. A name is the loaded bytes' file, the pack members inside it ("chara/c01d.chr/
 * c01d.mds", "#entry:N" for a name repeated in its pack) and "#offset:N" for a model found inside a file or member at that offset, as
 * models.json indexes them; a configuration is indexed as a profile (C6). DC_ROUTE_C_CHECK=1 has every loader
 * resolve what it's given and say what doesn't.
 */

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace dc::data::model_index {

/** Where a motion's, weights' or bind pose's records lie in motion_records.bin (route C, C5): channels' and keys' counts, or matrices'. */
struct MotionPlace {
    std::uint64_t offset = 0;
    std::uint64_t channels = 0;
    std::uint64_t keys = 0;
    std::uint64_t matrices = 0;
    bool          bind = false;
};

/** One of models.json's sources: its bundle, what it is there (model, animations, bind_poses, weights, motion_channels, cloths, children,
 * profile) and which, and its bytes' CRC-32 and size where the converter recorded them. */
struct Entry {
    std::string                  alias;
    std::string                  bundle;
    std::string                  kind;
    std::optional<std::size_t>   index;
    std::optional<std::uint32_t> crc32;
    std::optional<std::uint64_t> size;
    std::optional<MotionPlace>   records;
    std::string                  name; /**< A profile's name in its character's document (C6). */
    std::string                  motion; /**< A motion's standard glTF in the data (docs/STANDARD_MOTIONS.md), if the converter wrote one. */
};

/** The name of the loaded bytes at `bytes`, as the converter names them; none where the data layer can't tell where they came from. */
std::optional<std::string> AliasOf(const void *bytes);

/** models.json's entry for a name, ASCII case aside; a whole file's name also finds a model the converter found at its start
 * ("#offset:0"). */
std::optional<Entry> Find(std::string_view alias);

/**
 * Whether the loaded bytes at `bytes` are those `entry` was converted from: its handle (C8.2), or as many bytes within their member or file
 * and the same CRC-32 (asked once a source a data generation). A configuration's profile is read only then, so a datapack's own text for it
 * is played.
 */
bool Converted(const void *bytes, const Entry &entry);

/** Whether `bytes` are a handle naming `entry` (C8.2: the setup's last step replaces the disc's model files with them). */
bool IsHandle(const void *bytes, const Entry &entry);

/**
 * A model, motion, weights or bind pose is read by its name (C8.2), whatever the loader was given: its handle, or the disc's own file where the
 * data was set up before handles. Other bytes under its name (a datapack's own PS2 file) are said once on stderr.
 */
void ByName(const void *bytes, const Entry &entry);

/** A configuration's profile: its character's document, as the data keeps it, and the profile's name in it. */
struct Profile {
    std::string document;
    std::string name;
};

/** The profile a configuration (`<character pack>/<stem>.cfg`) became, if its character's document holds one of that name. */
std::optional<Profile> FindProfile(std::string_view alias);

/** IEEE CRC-32, as the converter records sources'. */
std::uint32_t Crc32(std::span<const std::uint8_t> bytes);

/** Whether DC_ROUTE_C_CHECK=1. */
bool Checking();

/**
 * With checking on: whether the bytes a loader was given resolve to a source of one of `kinds` (or, for {"profile"}, a configuration's
 * profile) whose CRC-32 matches, and whose size is `size` where the loader knows it, counted, and the first failure of each name said.
 * Without checking, nothing.
 */
void Check(std::string_view loader, const void *bytes, std::initializer_list<std::string_view> kinds, std::size_t size = 0);

/** With checking on: a document's reading of a source that differs from the disc's (`what`), counted and said once a name. */
void Differs(std::string_view loader, std::string_view alias, std::string_view what);

/** The counts so far: loads resolved, not, and read from documents differing from the disc's. */
struct Counts {
    std::size_t resolved = 0;
    std::size_t unresolved = 0;
    std::size_t differing = 0;
};
Counts Counted();

} // namespace dc::data::model_index
