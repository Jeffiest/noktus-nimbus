#pragma once

// Where the texture stage puts what it makes. The names are the ones the data has always had, since Kazarov's texture converter made the
// first documents: the game finds a texture's document from its source's path by these same rules (Chronicle's texture_registry.cpp), and
// datapacks replace textures by these names.
//
// A source is named by its key: its path in the data, then for each container it's inside, "/<member>" (a pack's member, "#entry:<n>" added
// to a name the pack already used), or "#offset:<n>" (a picture found at that byte of a file that isn't a picture or a pack).

#include <set>
#include <string>
#include <string_view>

namespace noktus::convert {

/** A path's part made safe: ASCII letters, digits, '.', '_' and '-' kept, every other byte written %XX. */
std::string SafeComponent(std::string_view part);

/**
 * The document a source was first named by, below textures/: its key's containers as folders, its own extension in the name
 * ("panel.im2" is "panel_im2.json"). The first names of its pictures come from it.
 */
std::string SourceDocument(std::string_view key);

/**
 * Where a source's document is published, from the data's root: textures/, the folders of its path but none named for a container, a
 * character's name before its own if it's inside a .chr, and the FNV-1a of its key if it's inside any container. A path over 160
 * characters is named by its key's SHA-256 instead.
 */
std::string DocumentPath(std::string_view key);

/**
 * As DocumentPath, but from the source's oldest name (each container a folder, the source's .img or .tm2 a .json) and with no FNV-1a:
 * what the data's model converter has always named a memory card icon's picture from, which the icon's glTF refers to.
 */
std::string UntaggedDocumentPath(std::string_view key);

/** Whether any part of the key but its last is a file (has an extension): whether the source is inside a container. */
bool InContainer(std::string_view key);

/**
 * `candidate`, or if `used` already holds it in any case, a name from `identity`'s SHA-256 beside it; a name over 160 characters is
 * replaced by one from the digest. The name returned is added to `used`, which holds lower-case names.
 */
std::string Reserve(const std::string &candidate, std::string_view identity, std::set<std::string> &used);

/** ASCII letters lowered, nothing else. */
std::string Lower(std::string_view text);

} // namespace noktus::convert
