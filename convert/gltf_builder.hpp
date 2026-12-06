#pragma once

// glTF documents as the model stage builds them: the JSON, with its binary buffers held beside it until the bundle is written, when they
// become one `<bundle>.gltf.bin`. Accessors hold floats, joint indices or sparse morph axes; animation keys go in a view of their own after
// everything else, each distinct run of them stored once.

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include <nlohmann/json.hpp>

#include "bytes.hpp"
#include "model_math.hpp"

namespace noktus::convert {

/** What the glTF's "asset" says made it. */
inline constexpr std::string_view kGenerator = "noktus-convert";

/** `doc` and `bin` as one glTF binary (.glb): the JSON chunk padded with spaces, the binary chunk, if any, with zeros. */
Bytes Glb(const nlohmann::json &doc, const Bytes &bin);

/** A document and the buffers its "buffers" entries stand for, in order. */
struct GltfDocument {
    nlohmann::json     doc;
    std::vector<Bytes> buffers;
};

/** How animated frames were said in standard glTF, for the stage's log. */
struct TransformStats {
    std::size_t              plain = 0;   /**< Their keys are glTF's own. */
    std::size_t              baked = 0;   /**< Rotation and scale baked again at every frame. */
    float                    baked_error = 0;
    std::vector<std::string> helpers;     /**< Frames that keep a shear helper node, and why. */
    std::size_t              boundary_keys = 0;
    std::size_t              morphed = 0;        /**< Meshes with morph targets. */
    std::size_t              morph_targets = 0;
    std::size_t              morph_unlike = 0;   /**< Vertex channels keyed at other frames than their frame's first, moved by its keys;
                                                      and frames whose vertex channels aren't one run of their own. */
    std::vector<std::string> morph_unlike_names; /**< A few of them. */

    void Add(const TransformStats &other);
};

class GltfBuilder {
public:
    GltfBuilder();

    nlohmann::json doc;
    /** The shear helper child of each node whose scale-then-rotate pose shears. */
    std::map<std::size_t, std::size_t> rotation_nodes;
    /** Helpers whose authored scale resets when the game's rotation keys replace the matrix. */
    std::set<std::size_t> reset_rotation_scale;
    /** Nodes whose rotation and scale are baked again from the game's pose at every frame. */
    std::set<std::size_t> baked;
    /** The authored matrix of each node a clip has split into translation, rotation and scale. */
    std::map<std::size_t, Matrix> authored;
    /** A morphed mesh's poses in one motion: the motion's key frames for the mesh's vertices, in order, and which target each is (none
     *  at rest). Between two, the mesh is the blend of the two. */
    struct MorphPoses {
        std::vector<std::uint64_t>              frames;
        std::vector<std::optional<std::size_t>> targets;
    };
    /** Each morphed mesh's number of targets. */
    std::map<std::size_t, std::size_t> morph_targets;
    /** Each morphed mesh's poses, by the motion: its channels' first address. */
    std::map<std::pair<std::size_t, const void *>, MorphPoses> morph_poses;
    TransformStats                                             stats;

    std::size_t Accessor(std::span<const float> values, std::size_t width, const char *type, bool bounds);
    std::size_t AnimationAccessor(std::span<const float> values, std::size_t width, bool bounds);
    /** Four unsigned shorts a vertex: its joints, or the game's stream entries it was made from. */
    std::size_t Joints(std::span<const std::uint16_t> values);
    /** Little-endian words in a buffer view of their own, for what the game reads that glTF has no place for (a model's records, route C):
     *  the view's index. */
    std::size_t Words(std::span<const std::uint32_t> values);
    /** A primitive's triangles, as indices of its vertices: unsigned shorts where they all fit below 65535, else unsigned words. */
    std::size_t Indices(std::span<const std::uint32_t> values);
    /** A morph target of `count` vertices moving `indices` by `moves` (three floats each), every other vertex still. */
    std::size_t SparseMoves(std::size_t count, std::span<const std::uint32_t> indices, std::span<const float> moves);

    /** The document and its one buffer; empty lists and a scene without nodes left out. */
    GltfDocument Finish();

private:
    void Align();

    Bytes                                                                            buffer_;
    Bytes                                                                            animation_bytes_;
    std::vector<std::size_t>                                                         animation_accessors_;
    std::map<std::tuple<std::vector<std::uint32_t>, std::size_t, bool>, std::size_t> shared_;
};

/** Lists in "extensionsUsed" the extensions the document's materials use (none: the list left out). */
void NameExtensions(nlohmann::json &doc);
/** A document of nothing but its "asset". */
GltfDocument EmptyGltf();
/** Appends `source`'s lists to `target`'s, its indices moved past `target`'s; returns where each list of `source` begins in `target`. */
std::map<std::string, std::size_t> MergeGltf(GltfDocument &target, const GltfDocument &source);
/** Merges a document's buffers into one, 4-byte aligned, pointed at as `<document>.bin`; none if it has no buffers. */
std::optional<Bytes> Externalize(GltfDocument &document, const std::string &path);
/** Puts a document's buffers inside it as data URIs. */
void Embed(GltfDocument &document);

/** A URI from one data file to another, each part of the target percent-encoded. */
std::string RelativeUri(std::string_view document, std::string_view target);
/** A path inside the data with "." and ".." resolved, from after its last "/data/" if it has one. */
std::string DataPath(std::string_view path);

} // namespace noktus::convert
