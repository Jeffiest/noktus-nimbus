#pragma once

/**
 * @file
 * The models' meshes as their glTF has them (docs/MODEL_FRAMEWORK.md, "Drawn as the game draws"), for the game to draw in place of
 * building them from the disc's MDTs: each MDT is found by its bytes in model_meshes.json, then its mesh read from its bundle, the bundle's
 * glTF parsed once (its animations left out) and only the mesh's own bytes read from the buffer. DC_GLTF_MODELS=0 builds them from the
 * MDTs, as before, for comparing.
 */

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace dc::data::model_meshes {

/**
 * How a primitive's surface is drawn, as its glTF material says (docs/MODEL_FRAMEWORK.md, "Materials drive the drawing"): standard glTF
 * where the material has no game codes (a pack's model), the codes of the frame it was converted from (extras.game_codes, read as
 * SetFrameAttr reads them) where it has.
 */
struct Look {
    enum class Blend : std::uint8_t { Opaque, Alpha, Add, Subtract };
    Blend blend = Blend::Alpha;
    int   alpha_ref = -1;        /**< The alpha test's reference, 0x80 opaque; -1 the game's own (none for a pack's model). */
    bool  depth_write = true;
    bool  ignore_depth = false;
    bool  cull = false;          /**< The side facing away isn't drawn. */
    bool  self_lit = false;      /**< At its own colour (unlit; the C code). */
    bool  boosted = false;       /**< Lit, its ambient raised by the main light (the T code). */
    bool  light = false;         /**< Glows with its own picture (emissive): a lamp, a window at night. */
    /**
     * The game's own model, converted from the disc: how it's drawn is the drawing frame's name's to say (its codes, as SetFrameAttr reads
     * them, and FrameNameIsLight), since the game finds a mesh by its bytes and one mesh can be drawn by frames named otherwise. A pack's
     * model (phase 5) is drawn as its material says.
     */
    bool  coded = false;
    bool  operator==(const Look &) const = default;
};

/** glTF's alpha modes. */
enum class AlphaMode : std::uint8_t { Opaque, Mask, Blend };

/**
 * A standard glTF material's look, a pack's model's: OPAQUE neither cut nor blended, MASK cut at its cut-off (the data's texels are the
 * game's doubled, 0x80 opaque) and otherwise solid, BLEND blended; one-sided unless double-sided; unlit self-lit; emissive a light.
 */
Look StandardLook(AlphaMode mode, float cutoff, bool double_sided, bool unlit, bool emissive);

/** The look the game's codes (what follows a frame name's "__") give, read as SetFrameAttr reads them, over a standard one. */
Look CodedLook(Look standard, std::string_view codes);

/** One primitive: consecutive strips of one material, as the game draws them. */
struct Run {
    std::optional<std::uint32_t> material;         /**< Which of the MDT's materials the game gives it, if any. */
    std::optional<Look>          look;             /**< Its glTF material's, where it has one. */
    std::uint32_t                first_vertex = 0; /**< Its vertices, which no other run shares. */
    std::uint32_t                vertex_count = 0;
    std::vector<std::uint32_t>   indices;          /**< Its triangles, as the mesh's vertices. */
};

/** A drawn MDT as its glTF has it, its vertices in the MDT's own space. */
struct Mesh {
    std::vector<std::array<float, 3>>         positions;
    std::vector<std::array<float, 3>>         normals;  /**< Of unit length. */
    std::vector<std::array<float, 2>>         uvs;      /**< As the MDT has them, before the game scales them to its texture. */
    std::vector<std::array<float, 4>>         colours;  /**< Empty where the MDT has none. */
    std::vector<std::array<std::uint16_t, 4>> sources;  /**< Per vertex: the MDT's position, normal, texture coordinate and colour (0xFFFF none). */
    std::vector<float>                        occlusion; /**< Per vertex, a world model's from its shape: 1 open, 0 closed in. Empty where it has none. */
    std::vector<Run>                          runs;
};

/** Whether the game draws its models from their glTF: unless DC_GLTF_MODELS=0. */
bool On();

/** Whether each model drawn from its MDT instead is said, with a running count (DC_GLTF_MODELS_CHECK=1). */
bool Checking();

/**
 * The mesh made from the MDT at `mdt` (its size word at 8 saying how far it runs), read from its glTF; null when the data has none for
 * these bytes, or its glTF can't be read.
 */
std::shared_ptr<const Mesh> Find(const void *mdt);

/** The same by the MDT's key (route C's records carry it): its bytes, as far as its header reaches, hashed, and how many. */
std::shared_ptr<const Mesh> FindByKey(std::string_view key);

/** An MDT's key, as model_meshes.json has it; none where its header's size can't be read. */
std::optional<std::string> KeyOf(const void *mdt);

/**
 * Whether models are drawn as their materials say (unless DC_MODEL_MATERIALS=0), and whether each draw's state is checked against the one
 * the frame's attributes give (DC_MODEL_MATERIALS_CHECK=1): with either, the materials are read.
 */
bool LooksOn();
bool LooksChecking();

/** Forgets the index and every bundle read, for when the data changes. */
void Reset();

} // namespace dc::data::model_meshes
