#pragma once

/**
 * @file
 * Models from datapacks (Chronicle roadmap/PACK_MODELS.md, phase 5): a pack replaces one of the game's models with a standard glTF at the
 * path export-model writes it (`chara/c01d/c01d.glb` for Toan). This part says which model is loading and where a pack's would lie.
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "data/model_meshes.hpp"

namespace dc::data::pack_models {

/** A model as the published data has it. */
struct Identity {
    std::string              bundle; /**< Its bundle's glTF, from the data's root ("chara/c01d.gltf"). */
    std::size_t              scene = 0;
    std::string              path;   /**< Where export-model writes it and a pack holds its replacement, without ".glb" ("chara/c01d/c01d"). */
    /** Every model with its very bytes (a character's copy in a dungeon's pack): a pack's model at any of their paths replaces it, `path`
     *  first. */
    std::vector<std::string> paths;
    std::string              file;   /**< A custom item's model: the very file its document names, in place of `paths` with either extension. */
};

/**
 * The model whose MDS is at `mds` (in memory as the game loaded it, before anything in it is changed), by its bytes (models.json's
 * "model_key"): `size` of them where known, else as far as its frames and meshes say. None when the data doesn't know it, or no pack holds
 * a model at all (then nothing is read), unless `always` (for tests).
 */
std::optional<Identity> Identify(const void *mds, std::size_t size = 0, bool always = false);

/**
 * The model the data has under `alias` (models.json's source, as a scene's document was found by it), by that source's "model_key": route C
 * (C8) knows a model by its name, not its bytes. As Identify otherwise.
 */
std::optional<Identity> IdentifyNamed(std::string_view alias, bool always = false);

/** A 4x4 transform, column by column, as glTF keeps it (and the game's matrices lie in memory). */
using Matrix = std::array<float, 16>;

/** a times b (b applied first), and an inverse, none for a singular one: the converter's (model_math.hpp), for the game's side. */
Matrix                Multiply(const Matrix &a, const Matrix &b);
std::optional<Matrix> Inverse(const Matrix &m);

/** A node of a pack's model: its name before any "__" codes, its parent, its place at rest, and the model's frame of that name. */
struct Node {
    std::string                name;
    int                        parent = -1;
    Matrix                     local{};
    std::optional<std::size_t> frame;
};

/** One primitive's triangles and what its vertices carry. */
struct Primitive {
    std::vector<std::array<float, 3>>         positions;
    std::vector<std::array<float, 3>>         normals;
    std::vector<std::array<float, 2>>         uvs;      /**< glTF's, v down the picture; zeros where it has none. */
    std::vector<std::array<float, 4>>         colours;  /**< Empty where it has none: white. */
    std::vector<std::array<std::uint16_t, 8>> joints;   /**< Skinned: the skin's joints moving each vertex, by weight. */
    std::vector<std::array<float, 8>>         weights;
    std::vector<float>                        occlusion; /**< `_OCCLUSION`, as export-model keeps it from the model stage (1 open); empty without. */
    std::vector<std::uint32_t>                indices;  /**< Triangles. */
    std::optional<std::size_t>                material;
};

/** A mesh on a node, skinned or carried by it. */
struct Mesh {
    std::size_t                node = 0;
    std::optional<std::size_t> skin;
    std::vector<Primitive>     primitives;
};

/** A skin: each joint the model's frame it is, and its inverse bind. */
struct Skin {
    std::vector<std::size_t> frames;
    std::vector<Matrix>      inverse_binds;
};

/** A picture: the game's texture of that name, kept with its animation and any texture pack over it, or the pack's own pixels. */
struct Picture {
    std::optional<std::string> game_texture;
    std::uint32_t               width = 0;
    std::uint32_t               height = 0;
    std::vector<std::uint8_t>   rgba;
};

struct Material {
    model_meshes::Look         look;
    std::array<float, 4>       colour{1.0f, 1.0f, 1.0f, 1.0f}; /**< Its base colour factor. */
    std::optional<std::size_t> picture;                         /**< Its base colour's. */
};

/** A pack's model, read and checked against the model it replaces. */
struct Model {
    std::string           file; /**< Which pack's file, for the log. */
    std::vector<Node>     nodes;
    std::vector<Mesh>     meshes;
    std::vector<Skin>     skins;
    std::vector<Picture>  pictures;
    std::vector<Material> materials;
};

/** Reads another file a `.gltf` names (a buffer, a picture) by its path from the data's root; false if it can't. */
using Neighbour = std::function<bool(std::string_view path, std::vector<std::uint8_t> &bytes)>;

/**
 * Reads a pack's model at `path` (from the data's root, `.glb` or `.gltf`) against the frames of the model it replaces (their names as the
 * MDS has them, codes and all), checking it: a glTF it can read, triangles only; every joint a frame of the model (by its name before "__",
 * ASCII case ignored); at most 8 joints a vertex; pictures it can read, at most 4096 a side; at most a million vertices. Null with `why`
 * said when any fails.
 */
std::shared_ptr<const Model> Read(std::span<const std::uint8_t> file, std::string_view path, std::span<const std::string> frames,
                                  const Neighbour &neighbour, std::string &why);

/**
 * A pack's model for the model `identity` names, read from the highest-priority pack holding one at any of its paths, once while the
 * packs and the data stay as they are; null if none does, or it fails its checks (the log says which file and why, once).
 */
std::shared_ptr<const Model> Find(const Identity &identity, std::span<const std::string> frames);

/** Forgets what was read, for when the data or the packs change. */
void Reset();

/**
 * While it lives, the models the game loads on this thread (not their shadows) are drawn as a custom item's own model, a pack's glTF at
 * `path` (from the data's root, `.glb` or `.gltf`; empty for none, the game's own), on the frames of the model loaded underneath, its
 * base's (docs/ITEM_FRAMEWORK.md, "Custom models"). Nested ones stand for their time.
 */
class ItemModel {
public:
    explicit ItemModel(std::string path);
    ~ItemModel();
    ItemModel(const ItemModel &) = delete;
    ItemModel &operator=(const ItemModel &) = delete;
};

/** The custom item model the loads in progress take (ItemModel), as the identity pack models are found by; none outside one. */
std::optional<Identity> ScopedItemModel();

} // namespace dc::data::pack_models
