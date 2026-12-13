#pragma once

/**
 * @file
 * Generated vegetation in place of the game's cutout tree crowns (docs/VEGETATION.md): a piece of the map whose cards show a crown's picture
 * (a region of an atlas, as vegetation.json's rules name it) draws a generated crown fitted to each tree's cards, its cards left out while it
 * does. Found as each piece's visual is built, before it's finished; drawn with the piece, at its matrix, in its shadows too.
 */

#include <array>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "data/pack_models.hpp"

namespace dc::render {
struct Draw3DVisual;
} // namespace dc::render

namespace dc::game::crowns {

/** Where the game's picture of a bark rule's parts has moss (Rule::moss): thickest where its u (way_u) or v is thick, running out towards
 *  edge on either side of it (a band from a trunk's foot up it; a strip along one side of a branch). */
struct MossPlace {
    bool  way_u = false;
    float thick = 0.0f;
    float edge = 0.0f;
};

/** A kind of crown: the picture its cards show (as packs name pictures), the region of it that's the crown (u0, v0, u1, v1), its model. */
struct Rule {
    std::string          picture;
    std::array<float, 4> region{};
    std::string          model; /**< A glTF from the data's root (a pack's), its nearest level the node "lod0", the next "lod1". */
    bool                 only_joining = false; /**< Its cards taken only where they join another rule's in one plant (a palm's curling
                                                    fronds, not the ground fern the same picture also makes). */
    bool                 by_corners = false;   /**< Its plants its cards joined by their corners (a palm's crown, its fronds one piece
                                                    meeting at its hub), not those whose boxes overlap: palms whose fronds reach into each
                                                    other stay apart, each on its own trunk. An only_joining rule's cards over one (its
                                                    curling fronds) join the nearest. */
    bool                 each_card = false;    /**< Each of its cards a plant of its own, its model (one unit up y from 0 to 1) laid along
                                                    the card (a strand: a vine, a moss garland, an ivy patch; a chain of cards a strand), all
                                                    of a piece's drawn as one mesh. */
    bool                 trunk = false;        /**< Each of its parts (a tree's trunk, a branch) a round tube along it, as thick as it is at
                                                    each height, standing in for it (a part that forks, its trunk's and each branch's tubes:
                                                    TrunkBranches), in its model's first material: its picture round it once and up it from
                                                    the part's place along the game's band (its region) to the band's top; its triangles still
                                                    the tree's trunk for its crown's limbs. */
    bool                 rock = false;         /**< Each of its parts (its triangles joined by their corners: a rock of a pile) a finer rock
                                                    standing in for it (RockMesh): its own shape and place, each triangle cut into sixteen
                                                    and its surface made rugged, in its model's first material on its own uvs (no atlas of
                                                    the game's). */
    bool                 poles = false;        /**< Each of its parts (its triangles joined by their corners: a board, a post, a rail) a pole:
                                                    its model (a log of radius 1 round y, 0 to 1 up it) laid along the part's longest way, as
                                                    thick as the part is across, all of a piece's drawn as one mesh (a fence's rails and posts). */
    bool                 bark = false;         /**< Each of its parts (its triangles joined by their corners: a trunk, a branch the map itself
                                                    draws) kept in its shape, made finer and rounded (BarkMesh), in its model's first material
                                                    on its own uvs: the ways the game's run, at the bark's real size (its model's "bark_tile"),
                                                    round it a whole number of times; moss (its model's "moss" marker) over it where moss says. */
    std::optional<MossPlace> moss;             /**< A bark rule's: where the game's picture has moss. */
    bool                 overgrown = false;    /**< Each group of its cards (boxes overlapping, as a plant's, only with its own rule's) whose
                                                    uvs span its region whole (a sign's board, its lettering) kept as the game draws it,
                                                    overgrown with its model's moss from its top down (OvergrownMoss). */
    bool                 fringe = false;       /**< Each of its parts (its triangles joined by their corners: a card of growth at a wall's or a
                                                    pillar's foot) kept as the game draws it and grown from its dense edge (the picture's
                                                    highest v): with a "moss" marker, its model's layer (lichen) laid over it as a mat rule's
                                                    is, from that edge (MatMoss); else its model (a tuft about a unit up y, laid as an
                                                    each_card model is) standing upright along that edge, and on a card lying flat a sparser
                                                    row further out (FringeTufts). */
    bool                 mat = false;          /**< Each of its parts (its triangles joined by their corners: a card of moss over an eave, a
                                                    wall's top) drawn as its model's moss instead, laid as the game's picture runs (MatMoss),
                                                    standing off it by the moss marker's size. */
};

/** The rules, from vegetation.json (world::vegetation); none: the game's crowns as it drew them. Pieces built after take them. */
void SetRules(std::vector<Rule> rules);

/** The rules as set. */
std::vector<Rule> Rules();

/** Whether any rules are set: a pack's vegetation.json was read (the High Detail Meshes pack on, or another's). */
bool HasRules();

/** One card of an each_card rule, in the piece's space: the middles of its two ends, the low v's and the high v's, and which way u runs
 *  across it (unit). */
struct Card {
    std::array<float, 3> from{};
    std::array<float, 3> to{};
    std::array<float, 3> across{1.0f, 0.0f, 0.0f};
    float                width = 0.0f; /**< How wide its end with two corners is, in the piece's units (a wrapping strand's trunk, Strands). */
};

/** How an each_card rule's model lies along a card (Strands): its own y (0 to 1) from the card's low v's end to its high v's, its x across
 *  the card against the way u grows, its z = x cross y out of the face the card's picture reads from; each unit, the model scaled by length.
 *  A model that hangs (its "hangs" marker) has its x straight down the piece (-y) instead, turning to the card's own x only as the card nears
 *  upright, its z square to both. None for a card of no length. */
struct CardFrame {
    std::array<std::array<float, 3>, 3> axes{};
    float                               length = 0.0f;
};
std::optional<CardFrame> FrameOf(const Card &card, bool hangs);

/** The way a card's strand runs at its two ends (unit, from its low v's end towards its high v's), so a chain of cards curves through its
 *  joints rather than bending at them: where another card's end meets one of its ends (within a hundredth of the shorter's length) and the
 *  chain turns there by less than kChainTurn, halfway between the two cards' ways; else its own way. Ends where several meet take the one
 *  running on most nearly straight. */
struct CardEnds {
    std::array<float, 3> from{};
    std::array<float, 3> to{};
};
inline constexpr float kChainTurn = 1.2f; // radians
std::vector<CardEnds> ChainTangents(std::span<const Card> cards);

/** A point of a card's strand t of the way along it (0 its low v's end, 1 its high v's; beyond, straight on), on the curve through its ends
 *  leaving each the way ends gives (a cubic Hermite curve, each way as long as the card), and the curve's way there (unit). */
struct CurvePoint {
    std::array<float, 3> at{};
    std::array<float, 3> way{};
};
CurvePoint AlongCurve(const Card &card, const CardEnds &ends, float t);

/** A trunk rule's part (Rule::trunk) as a round tube: its rings up it (each its middle, its radius, and as the game drew the part there, how
 *  far along its bark and its shading), and which of the picture's ways runs along it. */
struct TrunkShape {
    struct Ring {
        std::array<float, 3> at{};
        float                radius = 0.0f;
        float                along = 0.0f;                         /**< The bark's u (along_u) or v there. */
        std::array<float, 4> colour = {1.0f, 1.0f, 1.0f, 1.0f};   /**< The game's shading there (its corners' mean colour, 1 as drawn), if shaded. */
    };
    std::vector<Ring>    rings;
    bool                 along_u = false; /**< The bark's u runs along it (its v round it); else its v along, its u round. */
    bool                 shaded = false; /**< The game's part has colours of its own (shading baked in); else the game lights it as it draws. */
};

/** A trunk part's tube from its triangles' corners, their uvs and their colours (three a triangle; colours may be left out): its axis as a
 *  pole's (PoleOf), its rings from half its length apart at most to as far apart as it's thick, each from the corners nearest it (their
 *  middle, their mean distance from the axis through it, their mean bark along it and colour); the way of the picture whose uvs follow the
 *  axis runs along it. None for no triangle, no length or no thickness, or bark following neither way along the axis (a stub shorter than
 *  it's wide, a trunk and a large branch in one part). */
std::optional<TrunkShape> TrunkOf(std::span<const std::array<float, 3>> corners, std::span<const std::array<float, 2>> uvs,
                                  std::span<const std::array<float, 4>> colours = {});

/** Whether, and just under where, a part (its triangles, three corners each) first forks: of a few dozen levels up it, past its foot, the
 *  one below the lowest where it crosses in more than one ring (a trunk parting into branches). Infinity where it never forks. A trunk rule
 *  cuts a part that forks into tubes (TrunkBranches). */
float ForkHeight(std::span<const std::array<float, 3>> corners);

/** A trunk that forks (ForkHeight) as tubes, its trunk's and each branch's, from straight cuts across it (its triangles, three corners
 *  each, their uvs and colours, colours may be left out): at even heights up it, each closed ring where a cut crosses it (its middle, its
 *  mean distance from it less the slant of a leaning branch's cut, as far along the bark and shaded as the game drew it there), each
 *  linked to the nearest ring of the cut below; a run
 *  of rings one tube, each branch's starting from the ring it parts from. The trunk (a tube from its foot) stood upright under its top
 *  ring, its lowest part curving back over the game's foot at the game's girth, and carried down a little under the part's lowest corner.
 *  Its bark's way along it the uv that follows height. Empty where there's no height. */
std::vector<TrunkShape> TrunkBranches(std::span<const std::array<float, 3>> corners, std::span<const std::array<float, 2>> uvs,
                                      std::span<const std::array<float, 4>> colours);

/** Trunk parts' tubes in one mesh, twelve sides, facing out: each ring as wide and shaded as the game's part was there (colours only where
 *  every part is shaded); a picture round each once (u), and up it (v, 0 at the trunk's foot, 1 at its crown) as far as the ring's place
 *  along the game's band of its picture (band: u0, v0, u1, v1, the rule's region), whichever way the band runs up the trunk. With a tile
 *  (units a side of a tiling picture), the picture laid at that size instead: round each tube a whole number of times as near it as its mean
 *  girth allows, up it by the way along it from the height of its foot, tile_up units a picture up it where given (a picture taller than
 *  it's wide), else tile. No material. */
data::pack_models::Primitive TrunkTubes(std::span<const TrunkShape> trunks, const std::array<float, 4> &band, float tile = 0.0f, float tile_up = 0.0f);

/** A trunk rule's skirt of moss (its model's "moss" marker): how far above the tree's foot it reaches, how far it stands off the bark, in
 *  which of the model's materials. */
struct MossSkirt {
    float       height = 0.0f;
    float       standoff = 0.0f;
    std::size_t material = 0;
};

/** A skirt of moss over trunk parts' tubes, in one mesh (TrunkTubes' twelve sides, facing out, as shaded), standing off each by the skirt's
 *  standoff: each tube from its foot up to the skirt's height above its tree's foot, cut there (its tree's foot its own, or the foot of a
 *  tube either of its ends stands against, within twice that tube's radius there, and so on down: a stub on its trunk, a branch on its parent); a
 *  tiling picture round it as the bark is (tile, as TrunkTubes'), up it from 0 at the tree's foot to 1 at the skirt's top. Empty where no
 *  tube reaches below its top. No material. */
data::pack_models::Primitive TrunkMoss(std::span<const TrunkShape> trunks, const MossSkirt &skirt, float tile = 0.0f);

/** A rock or bark rule's part (Rule::rock, Rule::bark): its triangles, three corners each, as the game drew them (place, normal, uv, colour;
 *  colours left out where the game's part has none). */
struct RockPart {
    std::vector<std::array<float, 3>> positions;
    std::vector<std::array<float, 3>> normals;
    std::vector<std::array<float, 2>> uvs;
    std::vector<std::array<float, 4>> colours;
};

/** A fringe rule's tufts on one part (Rule::fringe): each a card standing straight up the world from its foot, as tall as the model is laid
 *  (its length), across it a way of its own. Triangle by triangle (a part may be a strip of cards round a pillar's foot or a wall's corner):
 *  along its stretch of the part's dense edge (its two corners within 0.15 of the part's v's span of its highest v), the band's extent away
 *  from it there (the part's v's span at the triangle's world units per v) setting their size: kFringeUpright of it where the triangle stands
 *  up (a wall's grass, the band running up it), kFringeFlat where it lies down (an apron round a foot), where a second row stands 0.4 of the
 *  band out, smaller and half as many. kFringeSpacing of their size apart, a short stretch's share by chance, each placed and sized a little
 *  apart by a hash of where it is. None for a part of fewer than three corners or no v's span; none on a triangle of no such stretch. */
inline constexpr float kFringeUpright = 0.7f;
inline constexpr float kFringeFlat = 0.35f;
inline constexpr float kFringeSpacing = 0.6f;
std::vector<Card> FringeTufts(const RockPart &part);

/** Rock parts made finer, in one mesh: each triangle cut into 4^levels, each point rounded a little towards its corners' tangent planes
 *  (Phong tessellation, 0.12 of the way) and pushed along the part's smoothed normal there by a rugged noise of its place (a fourteenth of
 *  the part's size at most), so neighbouring triangles agree and the rock keeps its shape;
 *  colours between the corners'; each triangle wound to face the way its corners' normals do; normals smoothed over the new surface but
 *  not across an edge where the game's faces meet at more than 25 degrees, so a boulder keeps its faces. Its uvs the game's, between the
 *  corners', or with tile (the world
 *  units a picture's side covers) its own: each of the game's triangles projected along the axis it faces most. No material. */
data::pack_models::Primitive RockMesh(std::span<const RockPart> parts, int levels, float tile = 0.0f);

/** A bark rule's parts made finer (BarkMesh): the bark, and the moss over it. */
struct BarkMeshes {
    data::pack_models::Primitive bark;
    data::pack_models::Primitive moss;
};

/** Bark rule parts made finer, in one mesh, as RockMesh makes rocks but never rugged (the bark's relief is its picture's): each triangle cut
 *  into 4^levels and rounded, its own uvs the ways the game's run, each laid at its real size (tile units a picture's side, the units the
 *  game's picture spans that way on the part its median over the part's triangles); a way that closes round the part (a tube's seam) round
 *  it a whole number of times, as near that size as it allows. Where moss is given (and a standoff), the moss over it: the finer triangles
 *  where the game's uv that way (as stored: the forest's lie within the picture, none repeating it) lies within 0.85 of the way from thick
 *  to edge (a skirt's picture holds none past that), standing standoff
 *  off the bark; its picture along the moss's edge as the bark's other way, and across it from 0 at thick to 1 at edge (a skirt's picture:
 *  thick at its top row, running out up it), held at 0.95 past it. No material. */
BarkMeshes BarkMesh(std::span<const RockPart> parts, int levels, float tile, const std::optional<MossPlace> &moss = std::nullopt, float standoff = 0.0f);

/** One part of a poles rule's (Rule::poles), in the piece's space: from one end of its longest way to the other, through its middle, and its
 *  radius (half its mean thickness across). */
struct Pole {
    std::array<float, 3> from{};
    std::array<float, 3> to{};
    float                radius = 0.0f;
};

/** A part's pole, from its triangles' corners (three a triangle): its longest way (its longest edge's, with every edge nearly along it), end
 *  to end over its corners, through the middle of their box across; half the mean of its two spans across for its radius. None for no
 *  triangle or a part of no length. */
std::optional<Pole> PoleOf(std::span<const std::array<float, 3>> corners);

/** A fence the game draws flat on cards (an each_card rule whose model has "rail" and "post" markers), made poles: each rail (its share of
 *  the way across from a card's low u edge to its high, its radius a share of the card's width) along each card; each post (its share of
 *  the way along) across it, from its lower side to its higher, as thick; one post where two cards' ends meet. With sag (its depth and its
 *  radius, shares as theirs are), each card also a rope hung from its high v end's corners down through that share of the way to its low v
 *  end's middle, as eight straight lengths each a radius longer at both ends (a rope railing drawn as a card of a hanging rope). */
std::vector<Pole> CardPoles(std::span<const std::array<float, 2>> rails, std::span<const std::array<float, 2>> posts, std::span<const Card> cards,
                            std::optional<std::array<float, 2>> sag = std::nullopt);

/** An overgrown rule's group (Rule::overgrown) overgrown with moss, in one mesh: none unless its parts' uvs span 0.9 of its region each
 *  way (a sign's board showing its lettering whole, not a torch's strap of the same picture); else each of its triangles (but those looking
 *  down, an underside) from the group's top down as far as 0.85 of reach (a skirt's picture runs out there), cut there, standing standoff
 *  off it along the way it faces (the
 *  game's normals' way), its picture along each face's level way and down it at reach a side, 0 at its top (a face looking up, its top,
 *  laid along the group, its corners' principal axis across the ground, and out from its middle to its edges); shaded as the game's parts
 *  are, where they are. No material. */
data::pack_models::Primitive OvergrownMoss(std::span<const RockPart> parts, const std::array<float, 4> &region, float reach, float standoff);

/** A mat rule's part (Rule::mat) as moss in its place, in one mesh: each of its triangles on both its faces, each standing standoff off its
 *  own side (the game draws its cards from either side, many facing into the wall or roof they lie on); its picture down it across its own
 *  v, 0 at whichever end of it lies higher in the world (moss grows down from an eave, a wall's top, a ridge; the game lays these cards
 *  either way up; from_high_v: at its picture's highest v, a fringe's dense edge, its foot) to 1 at the other, cut at 0.85 (a skirt's picture
 *  runs out there), and across it at the same scale, the world length its v span runs (along each face's level way, or a face lying flat along
 *  the part's principal axis). Shaded as the game's part is, where it is. No material. */
data::pack_models::Primitive MatMoss(const RockPart &part, float standoff, bool from_high_v = false);

/** A tree's crown cards' box, in the piece's space, and the rule they're of; for an each_card rule, all its cards in the piece, each; for a
 *  poles rule, its parts' poles. */
struct Tree {
    std::array<float, 3> low{};
    std::array<float, 3> high{};
    int                  rule = -1;
    std::vector<Card>    cards;
    std::vector<Pole>    poles;
    std::vector<TrunkShape> trunks;
    std::vector<RockPart> rocks;
    std::vector<RockPart> barks;
    std::vector<RockPart> overgrown;
    float                flat_width = 0.0f; /**< All its cards in one upright plane (a tuft's single card): that plane's width across; else 0. */
};

/**
 * Find's first step: moves a visual's triangles on a rule's picture (picture_of names a texture handle's) whose every corner lies within its
 * region into strips of their own after each strip's others, marked stood_in, and returns the trees they make (cards whose boxes overlap,
 * whichever rule's; a tree the rule of the most of its cards). The visual unchanged and none where it has no such cards.
 */
std::vector<Tree> SplitCards(render::Draw3DVisual &visual, std::span<const Rule> rules, const std::function<std::string(int)> &picture_of);

/** A triangle's corners. */
using Triangle = std::array<std::array<float, 3>, 3>;

/** The end of a trunk or branch: where it ends, which way it grows there, and how thick it is. */
struct Tip {
    std::array<float, 3> at{};
    std::array<float, 3> toward{0.0f, 1.0f, 0.0f};
    float                thickness = 0.0f;
};

/**
 * The ends of a tree's trunk and branches, from their triangles (in one space, +y up): corners of its upper part that no corner sharing an
 * edge with them rises above, one for each end (a fork's branch as well as its trunk), each growing the way it rises from the corners a
 * little below it, as thick as it is there. None for too few corners.
 */
std::vector<Tip> Tips(std::span<const Triangle> triangles);

/** A trunk's bark: its texture (the game's name for it), the box of its uvs as the game draws them (u0, v0, u1, v1), how far v goes
 *  along it per unit of its length and which way, and its vertices' colour, which limbs in it take. */
struct Bark {
    std::string          texture;
    std::array<float, 4> uv{};
    float                v_per_unit = 0.0f;
    bool                 v_up = false;                        /**< Its v grows as it rises (else falls). */
    std::array<float, 4> colour{1.0f, 1.0f, 1.0f, 1.0f};      /**< Its vertices' colour, in the game's units (1 as the art). */
};

/**
 * Limbs grown from a tree's tips into its crown's lobes (middle and size, in the same space), branching: each lobe in turn, the nearest to
 * what's grown so far, a limb from the nearest point of it (a tip, or a limb's end in another lobe; up rather than down), carrying on the
 * way that point grows and curving most of the way to the lobe's middle, narrowing to half; the first from a point nearly as thick as it,
 * the rest thinner.
 * Positions, normals, uvs and occlusion; no material set. Its uvs: with a bark, within the trunk's box of it (round each limb across its
 * width, along at the trunk's density, there and back), else round it 0 to 1 and along it in its own circumferences.
 */
data::pack_models::Primitive GrowLimbs(std::span<const Tip> tips, std::span<const std::array<float, 4>> lobes, int sides, int steps,
                                       const Bark *bark = nullptr);

/**
 * Marks a visual's crown cards (its triangles on a rule's picture, every corner within the region) as stood in, in strips of their own, and
 * gives it a stand-in drawing a generated crown fitted to each tree's cards (cards whose boxes overlap). Before the visual is finished; nothing
 * where it has none or the rule's model can't be read.
 */
void Find(render::Draw3DVisual &visual);

/** A frame of a model just built: its visual's block and where it stands in the model at rest. */
struct Framed {
    const void           *block = nullptr;
    std::array<float, 16> world{};
};

/** A model's frames are about to be built: what Find keeps for Connect is kept from now (and only now), anything before let go. */
void BeginModel();

/**
 * Once a model's frames are built: each crown found among them (Find) takes the trunk pieces among them whose tops stand under it, and grows
 * its limbs from their tips (Tips, GrowLimbs) into the generated crown's lobes, in place of the model's own limbs. A tree without a trunk
 * found keeps them. Lets go of what Find kept for it.
 */
void Connect(std::span<const Framed> frames);

} // namespace dc::game::crowns
