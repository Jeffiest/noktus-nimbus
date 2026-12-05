#pragma once

// The game's model records, and where they're found.
//
// An MDS is a scene: "MDS\0", then at 8 its frame count and at 12 where its frame records start. A frame record (at least 112 bytes;
// its size at 4) holds a name of 32 bytes at 8, where its mesh is (an MDT, from the scene's start) at 40, its parent at 44 and its local
// matrix at 48.
//
// An MDT is a mesh: "MDT\0", its size at 8, then a count and an offset each for its positions (12, 16), normals (20, 24), colours (28,
// 32), its mesh section (40, a strip list or a collision mesh's triangle set), texture coordinates (44, 48) and materials (52, 56, 96
// bytes each). Streams hold four floats a value.
//
// A MOT (motion) or WGT (skin weights) is a chain of channels, 32 bytes each (the frame it drives, a target, a kind, its key count at 16,
// the distance to the next at 20, 0 on the last), each followed by its 32-byte keys. A BBP is bind matrices, 64 bytes each.
//
// Records are found the way the data's converter always found them: a file's pack members by name, and any other file searched for
// whole MDS and MDT records; a resource is named by its key (texture_names.hpp says how).

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "bytes.hpp"
#include "model_math.hpp"

namespace noktus::convert {

using View = std::span<const unsigned char>;

/** A model resource: a file, a pack member, or a record found inside either. */
struct Resource {
    std::string alias;
    Bytes       data;
};

/** A pack's member, as the model stage reads packs: stricter than the game, to tell a pack from anything else. */
struct PackEntry {
    std::string name;
    std::size_t start = 0;
    std::size_t size = 0;
};
std::optional<std::vector<PackEntry>> ModelPack(View bytes);

/** How far an MDT or MDS record reaches; a Failure if the bytes aren't one. */
std::size_t MeshExtent(View bytes);
std::size_t SceneExtent(View bytes);

/** Every model resource in a file or member, appended to `out`: characters and their members, and records found at offsets. */
void Discover(View bytes, const std::string &alias, std::vector<Resource> &out, int depth = 0);

/** A MOT's or WGT's channels; a Failure if it isn't one. */
std::vector<MotionChannel> ReadChannels(const Resource &resource);
/** A BBP's matrices; a Failure if it isn't one. */
std::vector<Matrix> ReadBindPose(const Resource &resource);

/** `count` floats at `at`; a Failure if any isn't a number. */
std::vector<float> Floats(View bytes, std::size_t at, std::size_t count);
/** A record's name: to its zero, printable ASCII kept, every other byte written %XX. */
std::string RecordName(View bytes);

/** A collision mesh's triangles (three positions, an attribute record, a spare word), or none if the MDT is drawn. */
std::optional<std::vector<std::array<std::uint32_t, 5>>> CollisionPolygons(View mdt);

/** The MDT's mesh section read as a collision set, whatever else it reads as (a collision loader reads any MDT so): its triangles, if
 * they lie within its size, each as it is (one naming a position the MDT doesn't hold is the game's to leave out). */
std::optional<std::vector<std::array<std::uint32_t, 5>>> CollisionSet(View mdt);
/** The words of `bytes[..size]` that are nonzero and outside every covered range, as [offset, word]. */
std::vector<std::array<std::uint32_t, 2>> PaddingWords(View bytes, std::size_t size, const std::vector<std::pair<std::size_t, std::size_t>> &covered);
/** An MDT's 16 header words and the 4 that open its mesh section. */
std::vector<std::uint32_t> HeaderWords(View mdt, std::size_t face);

std::uint32_t Crc32(View bytes);

/**
 * What names a drawn MDT among the data's models (model_meshes.json): the bytes its header reaches (MeshExtent, within its size word at 8)
 * hashed, and how many. The game names the MDT it is about to draw the same way, from its bytes in memory, given as far as its size word
 * says; nothing if they aren't an MDT, or it reaches past them.
 */
std::optional<std::string> MeshKey(View mdt);

/**
 * What names a model (an MDS) among the data's (models.json's "model_key"): the bytes its frames and meshes reach (SceneExtent) hashed, and
 * how many. The game names the model it is loading the same way, from its bytes in memory, by which a pack's model for it is found;
 * nothing if they aren't an MDS.
 */
std::optional<std::string> ModelKey(View mds);

/** How the game draws a frame's model, from the codes after the first "__" in its name, read as SetFrameAttr reads them. */
struct FrameCodes {
    std::string        codes;              /**< As the name has them ("CFS"), empty for none. */
    bool               self_lit = false;   /**< C: at its own colour, the scene's light kept off it. */
    bool               boosted = false;    /**< T: lit, its ambient raised by the main light (C then left aside). */
    bool               unfogged = false;   /**< F. */
    bool               one_sided = false;  /**< S: a triangle facing away isn't drawn (the program with culling). */
    bool               depth_write = true; /**< Z clears it. */
    bool               ignore_depth = false; /**< O: drawn whatever is nearer. */
    int                blend = 0;          /**< APP adds (1), ANN takes away (-1); otherwise the usual blend. */
    std::optional<int> alpha_ref;          /**< Axx, hexadecimal: the alpha test's reference, 0x80 opaque. */
    bool               light = false;      /**< Self-lit and unfogged with the usual blend, and not a sky: a lamp, a window at night. */
};
FrameCodes ReadFrameCodes(std::string_view name);

// ---- Aliases ----

/** After the last '.', with an "#entry:" marker left off first: "mds", or "scn#offset:96" for a record in a scene file. */
std::string_view AliasExtension(std::string_view alias);
/** Before the last '.'. */
std::string_view AliasStem(std::string_view alias);
/** Before the last '/'. */
std::string_view AliasParent(std::string_view alias);
/** The last part's stem. */
std::string LeafStem(std::string_view alias);
bool        IsCharacter(std::string_view alias);
/** The nearest character pack the alias is inside, if any. */
std::optional<std::string_view> CharacterParent(std::string_view alias);
/** Where a resource's converted file goes, from the data's root: a character's members in "<name>.assets", markers as ".entry_3". */
std::string NativePath(std::string_view alias, std::string_view extension);

std::string LowerAscii(std::string_view text);

} // namespace noktus::convert
