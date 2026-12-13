#include "crowns.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <print>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "data/pack_models.hpp"
#include "pack_model_draw.hpp"
#include "platform/config.hpp"
#include "render/draw3d.hpp"
#include "render/foliage.hpp"
#include "render/sway.hpp"
#include "render/texture_registry.hpp"
#include "renderinfo.hpp"
#include "world/georama_view.hpp"

namespace dc::game::crowns {

namespace {

using data::pack_models::Matrix;

std::array<float, 3> Cross(const std::array<float, 3> &a, const std::array<float, 3> &b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

// How much nearer the eye a wrapping strand is drawn (render::foliage::Lift), in the game's units: 15 cm, enough that the forest's ivy
// stays whole in front of its trunks' bark, little enough that the plants at their feet still stand in front of it (2026-12-12).
constexpr float kStrandLift = 1.5f;

// DC_CROWNS_TRACE=1: each piece's crowns, where they're found and how they're fitted.

bool Tracing() {
    static const bool tracing = [] {
        const char *value = std::getenv("DC_CROWNS_TRACE");
        return value != nullptr && std::string_view(value) == "1";
    }();
    return tracing;
}

// DC_CROWNS=0: the game's crowns, the rules notwithstanding (for comparing).
bool Wanted() {
    static const bool wanted = [] {
        const char *value = std::getenv("DC_CROWNS");
        return value == nullptr || std::string_view(value) != "0";
    }();
    return wanted;
}

std::mutex        g_lock;
std::vector<Rule> g_rules;

// A rule's model, read once: its levels' leaves and limbs, each level's box, its lobes and its limbs' material, in its own space (+y up,
// metres).
struct Made {
    std::shared_ptr<const render::Draw3DReplacement> near;
    std::shared_ptr<const render::Draw3DReplacement> far;
    std::shared_ptr<const render::Draw3DReplacement> near_limbs;
    std::shared_ptr<const render::Draw3DReplacement> far_limbs;
    std::array<float, 3>                             low{};
    std::array<float, 3>                             high{};
    std::array<float, 3>                             far_low{};
    std::array<float, 3>                             far_high{};
    std::vector<std::array<float, 4>>                lobes; // each "lobe" marker's middle and size
    std::optional<std::size_t>                       limb_material;
    std::shared_ptr<const data::pack_models::Model>  model; // as read: an each_card rule's laid along its cards (Strands)
    std::optional<std::array<float, 3>>              hub; // its "hub" marker: where it grows from (a palm's fronds), set on its trunk's top
    bool leaves = false; // its "leaves" marker: its leaves are strips radiating from its y axis, each swaying of itself (render::sway::Shape)
    bool hangs = false;  // its "hangs" marker: laid along a card (Strands), its +x is the world's down, so what hangs from it hangs straight
    bool round = false;  // its "round" marker: on one flat card (a billboard tree), it stands as wide as the card both ways, as a leaves model does
    // Its "rail" and "post" markers: an each_card rule's card a fence drawn flat, made poles (CardPoles) its lod0 is laid along (Poles). A
    // rail along the card at its x of the way across from the card's low u edge to its high, a post across it at its y of the way along;
    // each its size of the card's width thick (radius).
    std::vector<std::array<float, 2>> rails;
    std::vector<std::array<float, 2>> posts;
    // Its "sag" marker: each card a rope hung from its high v end's corners, sagging its x of the way to its low v end's middle, its size
    // of the card's width thick (a rope railing the game draws as a card of a hanging rope).
    std::optional<std::array<float, 2>> sag;
    // Its "strand_sway" marker: its leaves sway, each of itself (render::sway::Shape::strand_cells), by this share of its card's length (the
    // marker's x), its leaves' picture of this many cells each way (the marker's size).
    std::optional<std::pair<float, int>> strand_sway;
    bool thin = false; // its "thin" marker: a strand thin as it is (a vine, moss, ivy), kept out of ambient occlusion's depth (render::foliage::Thin)
    // Its "wraps" marker: laid along a card on a trunk (ivy), its x bent round a cylinder behind the card, touching it down its middle, of this
    // many half the card's width (the marker's size), so its sides follow the bark round instead of standing off it as the flat card does.
    std::optional<float> wraps;
    // Its "bark_tile" marker: a trunk rule's bark a tiling picture laid at its real size, a side of it this many units (the marker's size)
    // round the tube and up it (TrunkTubes), rather than the game's band of its picture once up the trunk; a bark rule's so too (BarkMesh).
    std::optional<float> bark_tile;
    // Its "bark_tile_up" marker: a trunk rule's bark picture taller than it's wide (a photograph's), this many units up the tube (its size);
    // without it, as far up as round.
    std::optional<float> bark_tile_up;
    // Its "moss" marker: a trunk rule's tubes skirted in moss (TrunkMoss), in its material of the marker's y, up to its x above the tree's
    // foot, standing off the bark by its size; a bark rule's parts mossed where the rule's moss says (BarkMesh), in that material, so far off.
    std::optional<MossSkirt> moss;
};
std::map<std::string, std::shared_ptr<const Made>> g_made;

std::shared_ptr<const Made> MadeFor(const std::string &file) {
    if (const auto found = g_made.find(file); found != g_made.end()) {
        return found->second;
    }
    data::pack_models::Identity identity;
    identity.file = file;
    const std::shared_ptr<const data::pack_models::Model> model = data::pack_models::Find(identity, {});
    std::shared_ptr<Made> made;
    if (model) {
        made = std::make_shared<Made>();
        made->model = model;
        const std::array<std::string, 4> levels = {"lod0", "lod1", "lod0_limbs", "lod1_limbs"};
        const auto drawings = game::pack_model_draw::Standalone(model, levels);
        made->near = drawings[0];
        made->far = drawings[1];
        made->near_limbs = drawings[2];
        made->far_limbs = drawings[3];
        float spread = 1.0f;
        for (const data::pack_models::Node &node : model->nodes) {
            if (node.name == "leaves") {
                made->leaves = true;
            }
            if (node.name == "hangs") {
                made->hangs = true;
            }
            if (node.name == "round") {
                made->round = true;
            }
            if (node.name == "thin") {
                made->thin = true;
            }
            if (node.name == "wraps") {
                const float size = std::sqrt(node.local[0] * node.local[0] + node.local[1] * node.local[1] + node.local[2] * node.local[2]);
                made->wraps = std::max(size, 0.1f);
            }
            if (node.name == "strand_sway") {
                const float size = std::sqrt(node.local[0] * node.local[0] + node.local[1] * node.local[1] + node.local[2] * node.local[2]);
                made->strand_sway = std::pair{node.local[12], std::max(1, static_cast<int>(std::lround(size)))};
            }
            if (node.name == "bark_tile" || node.name == "bark_tile_up") {
                const float size = std::sqrt(node.local[0] * node.local[0] + node.local[1] * node.local[1] + node.local[2] * node.local[2]);
                if (size > 0.0f) {
                    (node.name == "bark_tile" ? made->bark_tile : made->bark_tile_up) = size;
                }
            }
            if (node.name == "moss") {
                const float size = std::sqrt(node.local[0] * node.local[0] + node.local[1] * node.local[1] + node.local[2] * node.local[2]);
                const long  material = std::lround(node.local[13]);
                if (node.local[12] > 0.0f && material >= 0 && static_cast<std::size_t>(material) < model->materials.size()) {
                    made->moss = MossSkirt{.height = node.local[12], .standoff = size, .material = static_cast<std::size_t>(material)};
                }
            }
            if (node.name == "hub") {
                made->hub = std::array<float, 3>{node.local[12], node.local[13], node.local[14]};
            }
            if (node.name == "spread") {
                const float size = std::sqrt(node.local[0] * node.local[0] + node.local[1] * node.local[1] + node.local[2] * node.local[2]);
                if (size > 0.0f) {
                    spread = size;
                }
            }
            if (node.name == "sag") {
                made->sag = std::array<float, 2>{node.local[12], std::sqrt(node.local[0] * node.local[0] + node.local[1] * node.local[1] + node.local[2] * node.local[2])};
            }
            if (node.name == "rail" || node.name == "post") {
                const float size = std::sqrt(node.local[0] * node.local[0] + node.local[1] * node.local[1] + node.local[2] * node.local[2]);
                (node.name == "rail" ? made->rails : made->posts).push_back({node.name == "rail" ? node.local[12] : node.local[13], size});
            }
            if (node.name == "lobe") {
                const float size = std::sqrt(node.local[0] * node.local[0] + node.local[1] * node.local[1] + node.local[2] * node.local[2]);
                made->lobes.push_back({node.local[12], node.local[13], node.local[14], size});
            }
        }
        for (const data::pack_models::Mesh &mesh : model->meshes) {
            if (model->nodes[mesh.node].name == "lod0_limbs" && !mesh.primitives.empty()) {
                made->limb_material = mesh.primitives.front().material;
            }
        }
        const auto box = game::pack_model_draw::PlacedBox(*model, "lod0");
        made->low = box[0];
        made->high = box[1];
        const auto far_box = game::pack_model_draw::PlacedBox(*model, "lod1");
        made->far_low = far_box[0];
        made->far_high = far_box[1];
        // Its "spread" marker: fitted as if its box were that many times smaller about its middle, so it reaches that much past the game's
        // cards each way (a palm's crown: the game's wide cards fill their box to its edge, where a frond narrows to its tip).
        for (auto [low, high] : {std::pair{&made->low, &made->high}, std::pair{&made->far_low, &made->far_high}}) {
            for (std::size_t k = 0; k < 3 && spread != 1.0f; k++) {
                const float middle = 0.5f * ((*low)[k] + (*high)[k]);
                (*low)[k] = middle + ((*low)[k] - middle) / spread;
                (*high)[k] = middle + ((*high)[k] - middle) / spread;
            }
        }
        if (made->far && (made->far_high[0] <= made->far_low[0] || made->far_high[1] <= made->far_low[1] || made->far_high[2] <= made->far_low[2])) {
            made->far.reset();
        }
        if (!made->near || made->high[0] <= made->low[0] || made->high[1] <= made->low[1] || made->high[2] <= made->low[2]) {
            std::println(stderr, "vegetation: {}: no level \"lod0\" to draw; the game's crowns are drawn", file);
            made.reset();
        }
    } else {
        std::println(stderr, "vegetation: {}: a model the game can't read; the game's crowns are drawn", file);
    }
    return g_made[file] = made;
}

// One of a strand rule's draws in a piece: a primitive's mesh along all its cards, and whether it's leaves (its material foliage), which sway.
struct StrandDraw {
    std::shared_ptr<const render::Draw3DReplacement> drawing;
    bool                                             leaves = false;
};

// One tree's crown: where its model stands in the piece (from its own space to the piece's), and its middle and width there; its limbs
// grown from its own trunk's tips, in the piece's space, where the tree has one (else the model's own limbs).
struct Placed {
    std::shared_ptr<const Made>                      made;
    Matrix                                           fit{};
    Matrix                                           far_fit{}; // its next level's, fitted by its own box
    std::array<float, 3>                             middle{};
    float                                            width = 0.0f;
    std::array<float, 3>                             low{};
    std::array<float, 3>                             high{};
    std::shared_ptr<const render::Draw3DReplacement> limbs;
    std::shared_ptr<const render::Draw3DReplacement> far_limbs; // into the next level's lobes, as it's fitted
    bool                                             shown = true; // false: its cards stay the game's (a hub's crown with no trunk under it)
    std::int32_t                                     part = -1;    // which of SplitCards' plants it is (a long one cut into several)
    std::vector<StrandDraw> strands; // an each_card rule's: its model along each card, one mesh a primitive
    float strand_flutter = 0.0f;     // and its leaves' flutter (StrandFlutter), in the piece's units
    bool strand = false; // an each_card rule's: no trunk, no limbs, no hub (Connect leaves it), shown only with strands made
    bool keeps = false;  // an overgrown or a fringe rule's: the game's parts drawn still, its moss or its tufts laid on them
    float                                            sway_from = 0.0f; // the height it sways from, in the piece: its trunk's lowest tip, else its foot
};

// How far a crown's top goes along the wind at the strongest, and how much its leaves flutter, shares of its height.
constexpr float kSwayBend = 0.12f;
constexpr float kSwayFlutter = 0.02f;

// An each_card rule's model laid along each of its cards (FrameOf), scaled alike by the card's length, bent along the chain's curve through its
// joints (ChainTangents, AlongCurve), so a chain of cards end to end is one strand, curving as a vine does, and a leaf keeps its shape. All the cards' in one mesh for each of lod0's primitives (its leaves, its stem): a piece's strands of a
// kind drawn at once, not a draw a card.
std::vector<StrandDraw> Strands(const Made &made, std::span<const Card> cards) {
    std::vector<StrandDraw> out;
    if (!made.model) {
        return out;
    }
    const auto  unit = [](std::array<float, 3> v) {
        const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        return l > 1e-6f ? std::array<float, 3>{v[0] / l, v[1] / l, v[2] / l} : std::array<float, 3>{};
    };
    const std::vector<CardEnds> ends = ChainTangents(cards);
    // How far across lod0 reaches either way, in the model's unit, over all its primitives: one cylinder a card for a wrapping model's
    // leaves and stem alike.
    float reach = 0.0f;
    for (const data::pack_models::Mesh &mesh : made.model->meshes) {
        if (mesh.skin || made.model->nodes[mesh.node].name != "lod0") {
            continue;
        }
        // Where its node stands at rest, as the points are laid out below.
        Matrix rest{};
        rest[0] = rest[5] = rest[10] = rest[15] = 1.0f;
        for (int n = static_cast<int>(mesh.node); n >= 0; n = made.model->nodes[static_cast<std::size_t>(n)].parent) {
            rest = data::pack_models::Multiply(made.model->nodes[static_cast<std::size_t>(n)].local, rest);
        }
        for (const data::pack_models::Primitive &primitive : mesh.primitives) {
            for (const auto &p : primitive.positions) {
                reach = std::max(reach, std::abs(rest[0] * p[0] + rest[4] * p[1] + rest[8] * p[2] + rest[12]));
            }
        }
    }
    for (const data::pack_models::Mesh &mesh : made.model->meshes) {
        if (mesh.skin || made.model->nodes[mesh.node].name != "lod0") {
            continue;
        }
        // Where its node stands in the model at rest.
        Matrix rest{};
        rest[0] = rest[5] = rest[10] = rest[15] = 1.0f;
        for (int n = static_cast<int>(mesh.node); n >= 0; n = made.model->nodes[static_cast<std::size_t>(n)].parent) {
            rest = data::pack_models::Multiply(made.model->nodes[static_cast<std::size_t>(n)].local, rest);
        }
        for (const data::pack_models::Primitive &primitive : mesh.primitives) {
            data::pack_models::Primitive merged;
            merged.material = primitive.material;
            // Its points and normals where its node stands, once; and the heights along the card they lie at, each worked out once a card.
            const std::size_t                 count = primitive.positions.size();
            std::vector<std::array<float, 3>> points(count);
            std::vector<std::array<float, 3>> normals(count);
            std::vector<float>                heights;
            std::vector<std::uint32_t>        height_of(count);
            for (std::size_t v = 0; v < count; v++) {
                const auto &raw = primitive.positions[v];
                const auto &raw_n = primitive.normals[v];
                points[v] = {rest[0] * raw[0] + rest[4] * raw[1] + rest[8] * raw[2] + rest[12], rest[1] * raw[0] + rest[5] * raw[1] + rest[9] * raw[2] + rest[13],
                             rest[2] * raw[0] + rest[6] * raw[1] + rest[10] * raw[2] + rest[14]};
                normals[v] = unit({rest[0] * raw_n[0] + rest[4] * raw_n[1] + rest[8] * raw_n[2], rest[1] * raw_n[0] + rest[5] * raw_n[1] + rest[9] * raw_n[2],
                                   rest[2] * raw_n[0] + rest[6] * raw_n[1] + rest[10] * raw_n[2]});
                heights.push_back(points[v][1]);
            }
            std::ranges::sort(heights);
            heights.erase(std::ranges::unique(heights).begin(), heights.end());
            for (std::size_t v = 0; v < count; v++) {
                height_of[v] = static_cast<std::uint32_t>(std::ranges::lower_bound(heights, points[v][1]) - heights.begin());
            }
            // At each height: the curve's point, its frame there, and that frame's normals (its inverse transpose, each axis the cross of the
            // other two, as x down needn't be square to y).
            struct Slice {
                std::array<float, 3>                at;
                std::array<std::array<float, 3>, 3> axes;
                std::array<std::array<float, 3>, 3> normal_axes;
            };
            std::vector<Slice> slices(heights.size());
            for (std::size_t c = 0; c < cards.size(); c++) {
                const Card &card = cards[c];
                const std::optional<CardFrame> frame = FrameOf(card, made.hangs);
                if (!frame) {
                    continue;
                }
                const float scale = frame->length; // the model's unit, y 0 to 1, onto the card's length
                for (std::size_t h = 0; h < heights.size(); h++) {
                    // Its height along the card on the chain's curve (ChainTangents), its x and z in the curve's frame there.
                    const CurvePoint curve = AlongCurve(card, ends[c], heights[h]);
                    const Card here{.from = curve.at, .to = {curve.at[0] + curve.way[0], curve.at[1] + curve.way[1], curve.at[2] + curve.way[2]},
                                    .across = card.across};
                    const std::optional<CardFrame> local = FrameOf(here, made.hangs);
                    const auto &axes = local ? local->axes : frame->axes;
                    slices[h] = {.at = curve.at, .axes = axes, .normal_axes = {Cross(axes[1], axes[2]), Cross(axes[2], axes[0]), Cross(axes[0], axes[1])}};
                }
                const auto base = static_cast<std::uint32_t>(merged.positions.size());
                // Wrapping, the trunk's radius behind the card: a cylinder along the card through its middle's depth; never so tight that
                // the model's own width turns past 80 degrees, where a model wider than its card (ivy's cluster cards) would fold flat.
                float radius = made.wraps && card.width > 1e-6f ? *made.wraps * card.width * 0.5f : 0.0f;
                if (radius > 0.0f) {
                    radius = std::max(radius, reach * scale / 1.4f);
                }
                for (std::size_t v = 0; v < count; v++) {
                    const Slice &slice = slices[height_of[v]];
                    const auto &x = slice.axes[0];
                    const auto &z = slice.axes[2];
                    const auto &[nx, ny, nz] = slice.normal_axes;
                    std::array<float, 3> n = normals[v];
                    float px = points[v][0] * scale;
                    float pz = points[v][2] * scale;
                    if (radius > 0.0f) {
                        // Round the cylinder by as far across as it lay, its height out from the bark kept; its normal turned with it. No
                        // further than a quarter turn: a tall, narrow card's leaves would go round behind the trunk.
                        const float turn = std::clamp(px / radius, -1.5707963f, 1.5707963f);
                        const float out = radius + pz;
                        const float s = std::sin(turn), c = std::cos(turn);
                        px = out * s;
                        pz = out * c - radius;
                        n = {n[0] * c + n[2] * s, n[1], -n[0] * s + n[2] * c};
                    }
                    merged.positions.push_back({slice.at[0] + x[0] * px + z[0] * pz, slice.at[1] + x[1] * px + z[1] * pz, slice.at[2] + x[2] * px + z[2] * pz});
                    merged.normals.push_back(unit({nx[0] * n[0] + ny[0] * n[1] + nz[0] * n[2], nx[1] * n[0] + ny[1] * n[1] + nz[1] * n[2],
                                                   nx[2] * n[0] + ny[2] * n[1] + nz[2] * n[2]}));
                    merged.uvs.push_back(primitive.uvs[v]);
                    if (!primitive.colours.empty()) {
                        merged.colours.push_back(primitive.colours[v]);
                    }
                    if (!primitive.occlusion.empty()) {
                        merged.occlusion.push_back(primitive.occlusion[v]);
                    }
                }
                for (const std::uint32_t index : primitive.indices) {
                    merged.indices.push_back(base + index);
                }
            }
            const bool leaves = primitive.material && *primitive.material < made.model->materials.size() &&
                                made.model->materials[*primitive.material].look.foliage;
            if (auto drawing = game::pack_model_draw::Extra(made.near, std::move(merged))) {
                out.push_back({.drawing = std::move(drawing), .leaves = leaves});
            }
        }
    }
    return out;
}

// A poles rule's model laid along each of its poles (Rule::poles): its y (0 to 1) from the pole's one end to its other, its x and z (radius
// 1) as wide as the pole's radius, all the poles' in one mesh for each of lod0's primitives. lod0's first primitive's v (0 to 1 along it, the
// picture round it once) runs on along the pole as far as the pole is long for its girth, so a long rail's bark isn't drawn out; its other
// primitives (a log's cut ends) keep theirs. Its "lashing" node's meshes, where it has one, round each post where a rail meets it.
std::vector<StrandDraw> Poles(const Made &made, std::span<const Pole> poles) {
    std::vector<StrandDraw> out;
    if (!made.model) {
        return out;
    }
    // Where a level pole's end meets an upright one (a rail's end at its post: nearer the post's middle line than the two radii and a half
    // of the rail's), the model's "lashing" (rope round y, radius 1, 0 to 1 up it) round the post there, as wide as the post and as tall
    // as the rail is thick, twice.
    std::vector<Pole> lashings;
    for (const Pole &rail : poles) {
        const std::array<float, 3> way = {rail.to[0] - rail.from[0], rail.to[1] - rail.from[1], rail.to[2] - rail.from[2]};
        const float length = std::sqrt(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
        if (!(length > 1e-4f) || std::abs(way[1]) > 0.8f * length) {
            continue;
        }
        for (const auto &end : {rail.from, rail.to}) {
            for (const Pole &post : poles) {
                const std::array<float, 3> up = {post.to[0] - post.from[0], post.to[1] - post.from[1], post.to[2] - post.from[2]};
                const float tall = std::sqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
                if (!(tall > 1e-4f) || up[1] < 0.8f * tall) {
                    continue;
                }
                const std::array<float, 3> d = {end[0] - post.from[0], end[1] - post.from[1], end[2] - post.from[2]};
                const float along = (d[0] * up[0] + d[1] * up[1] + d[2] * up[2]) / tall;
                if (along < 0.0f || along > tall) {
                    continue;
                }
                const std::array<float, 3> at = {post.from[0] + up[0] / tall * along, post.from[1] + up[1] / tall * along, post.from[2] + up[2] / tall * along};
                const float off = std::hypot(end[0] - at[0], end[1] - at[1], end[2] - at[2]);
                // Once a place: rails meeting a post from both sides at one height share a lashing.
                const bool lashed = std::ranges::any_of(lashings, [&](const Pole &other) {
                    const float mid = 0.5f * (other.from[1] + other.to[1]);
                    return std::hypot(other.from[0] - at[0], mid - at[1], other.from[2] - at[2]) < rail.radius;
                });
                if (off < post.radius + 2.5f * rail.radius && !lashed) {
                    const float half = rail.radius;
                    lashings.push_back({.from = {at[0] - up[0] / tall * half, at[1] - up[1] / tall * half, at[2] - up[2] / tall * half},
                                        .to = {at[0] + up[0] / tall * half, at[1] + up[1] / tall * half, at[2] + up[2] / tall * half},
                                        .radius = post.radius * 1.05f});
                    break;
                }
            }
        }
    }
    bool first = true;
    for (const data::pack_models::Mesh &mesh : made.model->meshes) {
        const std::string &node = made.model->nodes[mesh.node].name;
        if (mesh.skin || (node != "lod0" && node != "lashing")) {
            continue;
        }
        const bool lashing = node == "lashing";
        const std::span<const Pole> placed = lashing ? std::span<const Pole>(lashings) : poles;
        if (placed.empty()) {
            continue;
        }
        for (const data::pack_models::Primitive &primitive : mesh.primitives) {
            data::pack_models::Primitive merged;
            merged.material = primitive.material;
            for (const Pole &pole : placed) {
                const std::array<float, 3> way = {pole.to[0] - pole.from[0], pole.to[1] - pole.from[1], pole.to[2] - pole.from[2]};
                const float length = std::sqrt(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
                if (!(length > 1e-4f) || !(pole.radius > 0.0f)) {
                    continue;
                }
                const std::array<float, 3> y = {way[0] / length, way[1] / length, way[2] / length};
                // Across it: level where it can be (a rail's x along the ground), else along the world's x.
                const std::array<float, 3> side = std::abs(y[1]) < 0.9f ? Cross({0.0f, 1.0f, 0.0f}, y) : Cross({1.0f, 0.0f, 0.0f}, y);
                const float side_length = std::sqrt(side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
                const std::array<float, 3> x = {side[0] / side_length, side[1] / side_length, side[2] / side_length};
                const std::array<float, 3> z = Cross(x, y);
                const auto base = static_cast<std::uint32_t>(merged.positions.size());
                const float along = length / (6.2831853f * pole.radius);
                for (std::size_t v = 0; v < primitive.positions.size(); v++) {
                    const auto &p = primitive.positions[v];
                    const auto &n = primitive.normals[v];
                    merged.positions.push_back({pole.from[0] + y[0] * length * p[1] + (x[0] * p[0] + z[0] * p[2]) * pole.radius,
                                                pole.from[1] + y[1] * length * p[1] + (x[1] * p[0] + z[1] * p[2]) * pole.radius,
                                                pole.from[2] + y[2] * length * p[1] + (x[2] * p[0] + z[2] * p[2]) * pole.radius});
                    // Its normal through the stretch's inverse: across by the radius, along by the length.
                    std::array<float, 3> normal{};
                    for (std::size_t k = 0; k < 3; k++) {
                        normal[k] = x[k] * n[0] / pole.radius + y[k] * n[1] / length + z[k] * n[2] / pole.radius;
                    }
                    const float normal_length = std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
                    merged.normals.push_back(normal_length > 1e-9f ? std::array<float, 3>{normal[0] / normal_length, normal[1] / normal_length, normal[2] / normal_length}
                                                                   : y);
                    merged.uvs.push_back(first && !lashing ? std::array<float, 2>{primitive.uvs[v][0], primitive.uvs[v][1] * along} : primitive.uvs[v]);
                    if (!primitive.colours.empty()) {
                        merged.colours.push_back(primitive.colours[v]);
                    }
                    if (!primitive.occlusion.empty()) {
                        merged.occlusion.push_back(primitive.occlusion[v]);
                    }
                }
                for (const std::uint32_t index : primitive.indices) {
                    merged.indices.push_back(base + index);
                }
            }
            first = first && lashing;
            if (auto drawing = game::pack_model_draw::Extra(made.near, std::move(merged))) {
                out.push_back({.drawing = std::move(drawing), .leaves = false});
            }
        }
    }
    return out;
}

// A strand rule's leaves' flutter in a piece: the model's share (its "strand_sway" marker) of its cards' middle length, so a piece of long
// garland cards flutters as far, for its size, as one of short ivy cards. None without the marker.
float StrandFlutter(const Made &made, std::span<const Card> cards) {
    if (!made.strand_sway || cards.empty()) {
        return 0.0f;
    }
    std::vector<float> lengths;
    for (const Card &card : cards) {
        const float dx = card.to[0] - card.from[0], dy = card.to[1] - card.from[1], dz = card.to[2] - card.from[2];
        lengths.push_back(std::sqrt(dx * dx + dy * dy + dz * dz));
    }
    std::ranges::nth_element(lengths, lengths.begin() + static_cast<std::ptrdiff_t>(lengths.size() / 2));
    return made.strand_sway->first * lengths[lengths.size() / 2];
}

// A crown's sway (render::sway) in a draw's own space: the piece's (fit none) or its model's as fitted (fit): from sway_from out to its top or
// its foot, whichever is further (a palm's fronds hang below their hub).
// Its leaves flutter; its limbs only bend (each draw's flutter takes its phase from its own space, so limbs fluttering with leaves would part).
render::sway::Shape SwayShape(const Placed &tree, const Matrix *fit, bool leaves) {
    const float from = tree.sway_from;
    const float reach = std::max(tree.high[1] - from, from - tree.low[1]);
    render::sway::Shape shape{.base = tree.middle, .height = reach, .bend = kSwayBend, .flutter = leaves ? kSwayFlutter : 0.0f};
    shape.base[1] = from;
    if (fit != nullptr) {
        // The fit only scales and moves: into the model, each way at a time.
        const Matrix &m = *fit;
        shape.base = {(tree.middle[0] - m[12]) / m[0], (from - m[13]) / m[5], (tree.middle[2] - m[14]) / m[10]};
        shape.height = reach / m[5];
    }
    return shape;
}

// In Georama, a crown narrower than this share of its distance from the eye is drawn at its next level (lod1), where the model has one;
// walking through the town, always at its nearest (the owner, 2026-12-08: the change showed too close).
constexpr float kNearShare = 0.125f;

class Crowns final : public render::Draw3DStandIn {
public:
    std::vector<Placed> trees;

    bool Drawing(const float[4][4], const RenderInfo &) const override {
        // Options, Display, High Detail Meshes: Off draws the game's own cards in their place, at once.
        return Wanted() && platform::ConfigGet().high_detail_meshes;
    }

    bool Covers(std::int32_t part) const override {
        return std::ranges::any_of(trees, [&](const Placed &tree) { return tree.part == part && tree.shown && !tree.keeps; });
    }

    void Draw(const float model[4][4], const RenderInfo &info, int program) const override {
        Matrix drawing{};
        std::memcpy(drawing.data(), model, sizeof(drawing));
        const bool georama = world::InGeorama();
        for (const Placed &tree : trees) {
            if (!tree.shown) {
                continue;
            }
            if (tree.strand) {
                const render::foliage::Volume volume; // leaves seen from either side, in the occlusion as a crown's
                std::optional<render::foliage::Thin> thin;
                if (tree.made->thin) {
                    thin.emplace(); // a vine or moss in the occlusion's depth darkened the rock behind it in blocks (the owner, 2026-12-09)
                }
                // A strand bent round the trunk it lies on (ivy) dips into the game's few-sided trunk where it bulges past the bend; drawn
                // nearer the eye by a little, it stays in front of the bark (the owner's report, 2026-12-12). The trunks are in other models
                // than the ivy, out of reach as it's built.
                std::optional<render::foliage::Lift> lift;
                if (tree.made->wraps) {
                    lift.emplace(kStrandLift);
                }
                for (const StrandDraw &strand : tree.strands) {
                    // Its leaves each flutter of themselves in the wind, its stems still (fixed to the trunks and lines the game's cards are).
                    std::optional<render::sway::Shape> shape;
                    if (strand.leaves && tree.strand_flutter > 0.0f && tree.made->strand_sway) {
                        // Its gust taken where its strands are (their middle), not at the piece's origin.
                        shape = render::sway::Shape{.base = tree.middle, .height = 1.0f, .flutter = tree.strand_flutter,
                                                    .strand_cells = tree.made->strand_sway->second};
                    }
                    const render::sway::Scope sway(shape);
                    strand.drawing->Draw(model, info, program);
                }
                continue;
            }
            const std::array<float, 3> &m = tree.middle;
            const float dx = drawing[0] * m[0] + drawing[4] * m[1] + drawing[8] * m[2] + drawing[12] - info.view_position[0];
            const float dy = drawing[1] * m[0] + drawing[5] * m[1] + drawing[9] * m[2] + drawing[13] - info.view_position[1];
            const float dz = drawing[2] * m[0] + drawing[6] * m[1] + drawing[10] * m[2] + drawing[14] - info.view_position[2];
            const bool   near = !georama || tree.width >= kNearShare * std::sqrt(dx * dx + dy * dy + dz * dz) || !tree.made->far;
            const Matrix &fit = near ? tree.fit : tree.far_fit;
            const Matrix  at = data::pack_models::Multiply(drawing, fit);
            float         placed[4][4];
            std::memcpy(placed, at.data(), sizeof(placed));
            {
                render::sway::Shape leaves = SwayShape(tree, &fit, true); // the leaves, in the model as fitted
                leaves.leaves = tree.made->leaves;
                const render::sway::Scope swaying(leaves);
                const render::foliage::Volume volume;                             // a volume of cards: occluding, occluded, as a crown is
                (near ? tree.made->near : tree.made->far)->Draw(placed, info, program);
            }
            if (const auto &grown = near ? tree.limbs : tree.far_limbs) {
                const render::sway::Scope swaying(SwayShape(tree, nullptr, false)); // in the piece, bent as the leaves are: they bend as one
                grown->Draw(model, info, program);
            } else if (const auto &limbs = near ? tree.made->near_limbs : tree.made->far_limbs) {
                const render::sway::Scope swaying(SwayShape(tree, &fit, false));
                limbs->Draw(placed, info, program);
            }
        }
    }
};

// A group of cards lower than this share of its width is a flat lie of them, not a plant (SplitCards).
constexpr float kFlatShare = 0.125f;
// A plant's cards spread no more than this much longer one way than the other are a clump, fitted alike both ways across (Fit).
constexpr float kClumpAspect = 1.5f;

bool Within(const float uv[2], const std::array<float, 4> &region) {
    constexpr float kSlack = 1.0f / 64.0f; // the cards' corners sit on the region's edge, give or take a few texels (the game's padding)
    return uv[0] >= region[0] - kSlack && uv[0] <= region[2] + kSlack && uv[1] >= region[1] - kSlack && uv[1] <= region[3] + kSlack;
}

struct Box {
    std::array<float, 3> low{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    std::array<float, 3> high{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};
    void Add(const float p[3]) {
        for (int a = 0; a < 3; a++) {
            low[a] = std::min(low[a], p[a]);
            high[a] = std::max(high[a], p[a]);
        }
    }
    void Merge(const Box &other) {
        for (int a = 0; a < 3; a++) {
            low[a] = std::min(low[a], other.low[a]);
            high[a] = std::max(high[a], other.high[a]);
        }
    }
    bool Overlaps(const Box &other) const {
        for (int a = 0; a < 3; a++) {
            if (high[a] < other.low[a] || other.high[a] < low[a]) {
                return false;
            }
        }
        return true;
    }
};

// A plant's box, or a long, thin, low one (a hedge, a row of bushes) cut into lengths about as long as it's deep (or high), each a plant of
// its own: one model stretched along it would smear its leaves into streaks.
std::vector<Box> Segments(const Box &box) {
    const float along_x = box.high[0] - box.low[0];
    const float along_z = box.high[2] - box.low[2];
    const float tall = box.high[1] - box.low[1];
    const int   axis = along_x >= along_z ? 0 : 2;
    const float length = std::max(along_x, along_z);
    const float piece = 1.5f * std::max(std::min(along_x, along_z), tall);
    if (!(piece > 0.0f) || length <= 2.0f * piece) {
        return {box};
    }
    const int        count = std::min(static_cast<int>(std::ceil(length / piece)), 32);
    std::vector<Box> pieces;
    for (int k = 0; k < count; k++) {
        Box part = box;
        part.low[static_cast<std::size_t>(axis)] = box.low[static_cast<std::size_t>(axis)] + length * static_cast<float>(k) / static_cast<float>(count);
        part.high[static_cast<std::size_t>(axis)] = box.low[static_cast<std::size_t>(axis)] + length * static_cast<float>(k + 1) / static_cast<float>(count);
        pieces.push_back(part);
    }
    return pieces;
}

// A box's eight corners moved by a matrix, their box.
Box PlacedBounds(const Box &box, const Matrix &m) {
    Box out;
    for (int k = 0; k < 8; k++) {
        const float p[3] = {(k & 1) != 0 ? box.high[0] : box.low[0], (k & 2) != 0 ? box.high[1] : box.low[1], (k & 4) != 0 ? box.high[2] : box.low[2]};
        const float q[3] = {m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12], m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13],
                            m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]};
        out.Add(q);
    }
    return out;
}

// From the model's own space to the piece's (both +y up): its box onto the tree's cards' box.
Matrix Fit(const std::array<float, 3> &model_low, const std::array<float, 3> &model_high, const Box &tree) {
    const Box made{model_low, model_high};
    // Cards all in one upright plane say nothing of the plant's depth across it: at least half as deep as the less of its width the other way
    // and twice its height (a crown or a palm about as round as it's wide, a long low hedge no fatter than it's high).
    const float tall = tree.high[1] - tree.low[1];
    const float across_x = tree.high[0] - tree.low[0];
    const float across_z = tree.high[2] - tree.low[2];
    const float wide_x = std::max(across_x, 0.5f * std::min(across_z, 2.0f * tall));
    const float wide_z = std::max(across_z, 0.5f * std::min(across_x, 2.0f * tall));
    float       sx = wide_x / (made.high[0] - made.low[0]);
    const float sy = tall / (made.high[1] - made.low[1]);
    float       sz = wide_z / (made.high[2] - made.low[2]);
    // A clump (its cards' spread about as long one way as the other) is scaled alike both ways across, so it keeps its own shape: crossed cards
    // say how far a plant spreads, not that its leaves are wider one way (stretched, a fern's or a broad leaf's leaves came out broad). A row
    // (a hedge, longer one way) is fitted along it.
    if (std::max(wide_x, wide_z) <= kClumpAspect * std::min(wide_x, wide_z)) {
        sx = sz = std::sqrt(sx * sz);
    }
    const float mx = 0.5f * (made.low[0] + made.high[0]);
    const float mz = 0.5f * (made.low[2] + made.high[2]);
    const float tx = 0.5f * (tree.low[0] + tree.high[0]);
    const float tz = 0.5f * (tree.low[2] + tree.high[2]);
    // x' = tx + sx (x - mx); y' = the tree's bottom + sy (y - the model's bottom); z' = tz + sz (z - mz).
    Matrix m{};
    m[0] = sx;
    m[5] = sy;
    m[10] = sz;
    m[15] = 1.0f;
    m[12] = tx - sx * mx;
    m[13] = tree.low[1] - sy * made.low[1];
    m[14] = tz - sz * mz;
    return m;
}

// A trunk's triangles, in its piece's space: the triangles on a rule's picture that aren't its cards, gathered as each piece is built and
// joined to the crowns once its model's frames are (Connect).
struct Trunk {
    std::vector<Triangle>             triangles;
    std::vector<std::array<float, 4>> uvs;      // each triangle's uvs' box, as the game draws them (u0, v0, u1, v1)
    std::vector<std::array<float, 3>> vs;       // each corner's v, as the game draws it
    std::vector<std::array<float, 4>> colours;  // each triangle's corners' colour, in the game's units (1 as the art)
    std::vector<std::string>          textures; // each triangle's texture, by the game's name for it
};
std::map<const render::Draw3DVisual *, Trunk>                           g_trunks;
std::map<const render::Draw3DVisual *, std::shared_ptr<Crowns>>         g_waiting;
bool                                                                   g_loading = false; // between BeginModel and Connect

std::array<float, 3> Apply(const Matrix &m, const std::array<float, 3> &p) {
    return {m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12], m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13], m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]};
}

float Distance(const std::array<float, 3> &a, const std::array<float, 3> &b) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

std::array<float, 3> Unit(const std::array<float, 3> &v, const std::array<float, 3> &otherwise) {
    const float length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    return length > 1e-6f ? std::array<float, 3>{v[0] / length, v[1] / length, v[2] / length} : otherwise;
}

// Triangles joined where they share a corner: each piece of trunk or branch.
std::vector<std::vector<std::size_t>> Pieces(const std::vector<Triangle> &triangles) {
    std::vector<int> of(triangles.size());
    std::iota(of.begin(), of.end(), 0);
    const auto root = [&](int t) {
        while (of[static_cast<std::size_t>(t)] != t) {
            t = of[static_cast<std::size_t>(t)] = of[static_cast<std::size_t>(of[static_cast<std::size_t>(t)])];
        }
        return t;
    };
    std::map<std::array<std::int64_t, 3>, int> corner_of;
    for (std::size_t t = 0; t < triangles.size(); t++) {
        for (const auto &corner : triangles[t]) {
            const std::array<std::int64_t, 3> key = {std::llround(corner[0] * 64.0f), std::llround(corner[1] * 64.0f), std::llround(corner[2] * 64.0f)};
            const auto [at, added] = corner_of.emplace(key, static_cast<int>(t));
            if (!added) {
                of[static_cast<std::size_t>(root(static_cast<int>(t)))] = root(at->second);
            }
        }
    }
    std::map<int, std::vector<std::size_t>> pieces;
    for (std::size_t t = 0; t < triangles.size(); t++) {
        pieces[root(static_cast<int>(t))].push_back(t);
    }
    std::vector<std::vector<std::size_t>> out;
    for (auto &[r, piece] : pieces) {
        out.push_back(std::move(piece));
    }
    return out;
}


} // namespace

std::optional<CardFrame> FrameOf(const Card &card, bool hangs) {
    const auto unit = [](std::array<float, 3> v) {
        const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        return l > 1e-6f ? std::array<float, 3>{v[0] / l, v[1] / l, v[2] / l} : std::array<float, 3>{};
    };
    const std::array<float, 3> along = {card.to[0] - card.from[0], card.to[1] - card.from[1], card.to[2] - card.from[2]};
    const float                length = std::sqrt(along[0] * along[0] + along[1] * along[1] + along[2] * along[2]);
    if (!(length > 1e-6f)) {
        return std::nullopt;
    }
    const std::array<float, 3> y = unit(along);
    const float                lean = card.across[0] * y[0] + card.across[1] * y[1] + card.across[2] * y[2];
    const std::array<float, 3> square = {card.across[0] - y[0] * lean, card.across[1] - y[1] * lean, card.across[2] - y[2] * lean};
    std::array<float, 3>       x = unit(square);
    if (square[0] * square[0] + square[1] * square[1] + square[2] * square[2] < 1e-6f) {
        // Its u along its length: any way across it.
        x = unit(std::abs(y[1]) < 0.9f ? std::array<float, 3>{y[2], 0.0f, -y[0]} : std::array<float, 3>{0.0f, -y[2], y[1]});
    }
    // x against u, so z = x cross y comes out of the face the card's picture reads from (seen against the forest's ivy: the other way its
    // leaves lay inside the trunk).
    x = {-x[0], -x[1], -x[2]};
    std::array<float, 3> z = Cross(x, y);
    if (hangs) {
        // Its x straight down the world (the piece's -y), however the card lies: a garland's moss hangs as moss does, not out square from a
        // sloping strand. Along a strand nearly upright, down turns to the card's own across, as down along it would fold what hangs onto the
        // strand: the same way for every card of an upright run, whichever way each leans.
        const float                upright = std::clamp((std::abs(y[1]) - 0.8f) / 0.15f, 0.0f, 1.0f);
        const std::array<float, 3> down = {x[0] * upright, -(1.0f - upright) + x[1] * upright, x[2] * upright};
        if (down[0] * down[0] + down[1] * down[1] + down[2] * down[2] > 1e-6f) {
            x = unit(down);
            // z square to both, right-handed (never mirrored: the stem's tube would turn inside out), whichever way the card faced.
            z = unit(Cross(x, y));
        }
    }
    return CardFrame{.axes = {x, y, z}, .length = length};
}

std::vector<CardEnds> ChainTangents(std::span<const Card> cards) {
    const auto unit = [](std::array<float, 3> v) {
        const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        return l > 1e-6f ? std::array<float, 3>{v[0] / l, v[1] / l, v[2] / l} : std::array<float, 3>{};
    };
    const auto dot = [](const std::array<float, 3> &a, const std::array<float, 3> &b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    std::vector<std::array<float, 3>> ways(cards.size());
    std::vector<float>                lengths(cards.size());
    std::vector<CardEnds>             out(cards.size());
    for (std::size_t c = 0; c < cards.size(); c++) {
        const std::array<float, 3> along = {cards[c].to[0] - cards[c].from[0], cards[c].to[1] - cards[c].from[1], cards[c].to[2] - cards[c].from[2]};
        lengths[c] = std::sqrt(dot(along, along));
        ways[c] = unit(along);
        out[c] = {ways[c], ways[c]};
    }
    const float straightest = std::cos(kChainTurn);
    // Every card's ends in order along x, to find those meeting one without trying them all.
    struct End {
        float       x;
        std::size_t card;
        bool        high;
    };
    std::vector<End> sorted;
    sorted.reserve(2 * cards.size());
    for (std::size_t c = 0; c < cards.size(); c++) {
        sorted.push_back({cards[c].from[0], c, false});
        sorted.push_back({cards[c].to[0], c, true});
    }
    std::ranges::sort(sorted, {}, &End::x);
    for (std::size_t c = 0; c < cards.size(); c++) {
        for (const bool high : {false, true}) {
            // Out of the card at this end.
            const std::array<float, 3> &end = high ? cards[c].to : cards[c].from;
            const std::array<float, 3>  out_way = high ? ways[c] : std::array<float, 3>{-ways[c][0], -ways[c][1], -ways[c][2]};
            float                       best = straightest; // the other's way out must run back against this one's: a turn under kChainTurn
            std::optional<std::array<float, 3>> other_out;
            const float reach = 0.01f * lengths[c];
            const auto  first = std::ranges::lower_bound(sorted, end[0] - reach, {}, &End::x);
            for (auto it = first; it != sorted.end() && it->x <= end[0] + reach; ++it) {
                const std::size_t o = it->card;
                const bool        other_high = it->high;
                if (o == c) {
                    continue;
                }
                const float                 near = 0.01f * std::min(lengths[c], lengths[o]);
                const std::array<float, 3> &meet = other_high ? cards[o].to : cards[o].from;
                const std::array<float, 3>  gap = {meet[0] - end[0], meet[1] - end[1], meet[2] - end[2]};
                if (dot(gap, gap) > near * near) {
                    continue;
                }
                // Out of the other card beyond its end here: straight on, it runs back against this one's way out.
                const std::array<float, 3> leaves = other_high ? ways[o] : std::array<float, 3>{-ways[o][0], -ways[o][1], -ways[o][2]};
                if (const float against = -dot(out_way, leaves); against > best) {
                    best = against;
                    other_out = leaves;
                }
            }
            if (other_out) {
                const std::array<float, 3> joint = unit({out_way[0] - (*other_out)[0], out_way[1] - (*other_out)[1], out_way[2] - (*other_out)[2]});
                (high ? out[c].to : out[c].from) = high ? joint : std::array<float, 3>{-joint[0], -joint[1], -joint[2]};
            }
        }
    }
    return out;
}

CurvePoint AlongCurve(const Card &card, const CardEnds &ends, float t) {
    const std::array<float, 3> along = {card.to[0] - card.from[0], card.to[1] - card.from[1], card.to[2] - card.from[2]};
    const float                length = std::sqrt(along[0] * along[0] + along[1] * along[1] + along[2] * along[2]);
    const float                s = std::clamp(t, 0.0f, 1.0f);
    const float                s2 = s * s;
    const float                s3 = s2 * s;
    const float h00 = 2.0f * s3 - 3.0f * s2 + 1.0f, h10 = s3 - 2.0f * s2 + s, h01 = -2.0f * s3 + 3.0f * s2, h11 = s3 - s2;
    const float d00 = 6.0f * s2 - 6.0f * s, d10 = 3.0f * s2 - 4.0f * s + 1.0f, d01 = -6.0f * s2 + 6.0f * s, d11 = 3.0f * s2 - 2.0f * s;
    CurvePoint  point;
    std::array<float, 3> way{};
    for (int i = 0; i < 3; i++) {
        point.at[static_cast<std::size_t>(i)] = h00 * card.from[static_cast<std::size_t>(i)] + h10 * length * ends.from[static_cast<std::size_t>(i)] +
                                                h01 * card.to[static_cast<std::size_t>(i)] + h11 * length * ends.to[static_cast<std::size_t>(i)];
        way[static_cast<std::size_t>(i)] = d00 * card.from[static_cast<std::size_t>(i)] + d10 * length * ends.from[static_cast<std::size_t>(i)] +
                                           d01 * card.to[static_cast<std::size_t>(i)] + d11 * length * ends.to[static_cast<std::size_t>(i)];
    }
    const float l = std::sqrt(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
    point.way = l > 1e-6f ? std::array<float, 3>{way[0] / l, way[1] / l, way[2] / l} : (s < 0.5f ? ends.from : ends.to);
    // Beyond its ends, straight on.
    const float beyond = (t - s) * length;
    for (std::size_t i = 0; i < 3; i++) {
        point.at[i] += point.way[i] * beyond;
    }
    return point;
}

std::vector<Tip> Tips(std::span<const Triangle> triangles) {
    // Its corners, each once, and which corners each shares an edge with.
    std::vector<std::array<float, 3>>            corners;
    std::vector<std::vector<std::size_t>>        next_to;
    std::map<std::array<std::int64_t, 3>, std::size_t> index_of;
    const auto corner_index = [&](const std::array<float, 3> &p) {
        const std::array<std::int64_t, 3> key = {std::llround(p[0] * 64.0f), std::llround(p[1] * 64.0f), std::llround(p[2] * 64.0f)};
        const auto [at, added] = index_of.emplace(key, corners.size());
        if (added) {
            corners.push_back(p);
            next_to.emplace_back();
        }
        return at->second;
    };
    for (const Triangle &triangle : triangles) {
        const std::array<std::size_t, 3> c = {corner_index(triangle[0]), corner_index(triangle[1]), corner_index(triangle[2])};
        for (std::size_t e = 0; e < 3; e++) {
            next_to[c[e]].push_back(c[(e + 1) % 3]);
            next_to[c[(e + 1) % 3]].push_back(c[e]);
        }
    }
    if (corners.size() < 3) {
        return {}; // a flat card of a trunk, as the game's farther trees are, is four: its top edge's middle its tip
    }
    float bottom = std::numeric_limits<float>::max();
    float top = std::numeric_limits<float>::lowest();
    for (const auto &p : corners) {
        bottom = std::min(bottom, p[1]);
        top = std::max(top, p[1]);
    }
    const float height = top - bottom;
    if (height <= 1e-4f) {
        return {};
    }
    // Its thickness: how far its lowest corners lie from their middle.
    std::array<float, 3> foot{};
    std::size_t          at_foot = 0;
    for (const auto &p : corners) {
        if (p[1] <= bottom + 0.08f * height) {
            foot = {foot[0] + p[0], foot[1] + p[1], foot[2] + p[2]};
            at_foot++;
        }
    }
    foot = {foot[0] / static_cast<float>(at_foot), foot[1] / static_cast<float>(at_foot), foot[2] / static_cast<float>(at_foot)};
    float thickness = 0.0f;
    for (const auto &p : corners) {
        if (p[1] <= bottom + 0.08f * height) {
            thickness = std::max(thickness, std::hypot(p[0] - foot[0], p[2] - foot[2]));
        }
    }
    thickness = std::max(thickness, 0.02f * height);
    // Its ends: corners of its upper part that no corner joined to them rises above (a trunk's or branch's top ring; a ring partway up has
    // the next ring over it), one for each end, a fork's branch as well as the trunk it forks from.
    std::vector<std::size_t> ends;
    for (std::size_t c = 0; c < corners.size(); c++) {
        if (corners[c][1] >= bottom + 0.45f * height &&
            std::ranges::none_of(next_to[c], [&](std::size_t n) { return corners[n][1] > corners[c][1] + 1e-4f * height; })) {
            ends.push_back(c);
        }
    }
    std::ranges::sort(ends, std::greater<>{}, [&](std::size_t c) { return corners[c][1]; });
    const float ring = 2.2f * thickness; // the corners of one end's ring lie within this of each other (its width, and a little)
    std::vector<Tip> tips;
    for (const std::size_t c : ends) {
        const std::array<float, 3> &p = corners[c];
        if (std::ranges::any_of(tips, [&](const Tip &tip) { return Distance(tip.at, p) < ring; })) {
            continue;
        }
        // Its end's ring: the corners round it at about its height. Where it stands is the ring's middle, how thick it is the ring's width,
        // and which way it grows from the middle of the ring joined to it below, along its own trunk or branch (never a neighbour's).
        std::vector<std::size_t> ring_of;
        std::array<float, 3>     middle{};
        for (std::size_t q = 0; q < corners.size(); q++) {
            if (Distance(corners[q], p) < ring && corners[q][1] >= p[1] - ring) {
                ring_of.push_back(q);
                middle = {middle[0] + corners[q][0], middle[1] + corners[q][1], middle[2] + corners[q][2]};
            }
        }
        const auto n = static_cast<float>(ring_of.size());
        middle = {middle[0] / n, middle[1] / n, middle[2] / n};
        std::array<float, 3> below{};
        std::size_t          count = 0;
        for (const std::size_t r : ring_of) {
            for (const std::size_t q : next_to[r]) {
                if (corners[q][1] < middle[1] - 1e-3f * height && std::ranges::find(ring_of, q) == ring_of.end()) {
                    below = {below[0] + corners[q][0], below[1] + corners[q][1], below[2] + corners[q][2]};
                    count++;
                }
            }
        }
        Tip tip;
        tip.at = middle;
        tip.toward = {0.0f, 1.0f, 0.0f};
        if (count > 0) {
            below = {below[0] / static_cast<float>(count), below[1] / static_cast<float>(count), below[2] / static_cast<float>(count)};
            tip.toward = Unit({middle[0] - below[0], middle[1] - below[1], middle[2] - below[2]}, tip.toward);
        }
        float width = 0.0f;
        for (const std::size_t r : ring_of) {
            width = std::max(width, Distance(corners[r], middle));
        }
        tip.thickness = std::clamp(width, 0.25f * thickness, thickness);
        tips.push_back(tip);
    }
    return tips;
}

// How far below its crown's foot a piece of trunk must start, a share of the crown's height, to be its trunk, and how wide it may be at most,
// a share of the crown's width.
constexpr float kTrunkBelow = 0.25f;
constexpr float kTrunkWidest = 0.5f;

// How far a limb reaches from its tip towards its lobe's middle.
constexpr float kLimbReach = 0.8f;

data::pack_models::Primitive GrowLimbs(std::span<const Tip> tips, std::span<const std::array<float, 4>> lobes, int sides, int steps, const Bark *bark) {
    data::pack_models::Primitive limbs;
    if (tips.empty() || lobes.empty()) {
        return limbs;
    }
    // A branching tree out from the tips: each lobe in turn, the nearest to what's grown so far, grows from the nearest point of it (a tip,
    // or the end of a limb already grown into another lobe), so limbs run from lobe to neighbouring lobe through the crown, forking thinner,
    // rather than each from the trunk across the crown's gaps.
    std::vector<Tip>  grown(tips.begin(), tips.end());
    std::vector<int>  forks(grown.size(), 0);
    std::vector<bool> reached(lobes.size(), false);
    for (std::size_t round = 0; round < lobes.size(); round++) {
        std::size_t lobe = 0;
        std::size_t from = 0;
        float       best = std::numeric_limits<float>::max();
        for (std::size_t l = 0; l < lobes.size(); l++) {
            if (reached[l]) {
                continue;
            }
            const std::array<float, 3> middle = {lobes[l][0], lobes[l][1], lobes[l][2]};
            for (std::size_t g = 0; g < grown.size(); g++) {
                const float d = Distance(grown[g].at, middle) * (grown[g].at[1] <= middle[1] ? 1.0f : 2.0f); // up, rather than down
                if (d < best) {
                    best = d;
                    lobe = l;
                    from = g;
                }
            }
        }
        reached[lobe] = true;
        const Tip                  tip = grown[from];
        const std::array<float, 3> middle = {lobes[lobe][0], lobes[lobe][1], lobes[lobe][2]};
        // Into the lobe, stopping short of its middle: deep in its leaves, never out through a gap in them.
        const std::array<float, 3> to = {tip.at[0] + kLimbReach * (middle[0] - tip.at[0]), tip.at[1] + kLimbReach * (middle[1] - tip.at[1]),
                                         tip.at[2] + kLimbReach * (middle[2] - tip.at[2])};
        const float length = Distance(tip.at, to);
        // The first limb from a point carries it on nearly as thick; the rest fork off thinner; each narrows to half along its length.
        const float r0 = tip.thickness * (forks[from]++ == 0 ? 0.9f : 0.65f);
        const std::array<float, 3> p0 = {tip.at[0] - tip.toward[0] * r0, tip.at[1] - tip.toward[1] * r0, tip.at[2] - tip.toward[2] * r0};
        const std::array<float, 3> p1 = {tip.at[0] + tip.toward[0] * 0.35f * length, tip.at[1] + tip.toward[1] * 0.35f * length, tip.at[2] + tip.toward[2] * 0.35f * length};
        const std::array<float, 3> p2 = {tip.at[0] + 0.7f * (to[0] - tip.at[0]), tip.at[1] + 0.8f * (to[1] - tip.at[1]), tip.at[2] + 0.7f * (to[2] - tip.at[2])};
        grown.push_back({.at = to, .toward = Unit({to[0] - p2[0], to[1] - p2[1], to[2] - p2[2]}, tip.toward), .thickness = 0.5f * r0});
        forks.push_back(0);
        std::array<float, 3> last_side = {1.0f, 0.0f, 0.0f};
        float                along = 0.0f;
        float                travelled = 0.0f; // along it, in its own units
        std::array<float, 3> before = p0;
        const auto           first = static_cast<std::uint32_t>(limbs.positions.size());
        for (int i = 0; i <= steps; i++) {
            const float t = static_cast<float>(i) / static_cast<float>(steps);
            const float u = 1.0f - t;
            std::array<float, 3> at{};
            std::array<float, 3> ahead{};
            for (int a = 0; a < 3; a++) {
                at[a] = u * u * u * p0[a] + 3 * u * u * t * p1[a] + 3 * u * t * t * p2[a] + t * t * t * to[a];
                ahead[a] = 3 * u * u * (p1[a] - p0[a]) + 6 * u * t * (p2[a] - p1[a]) + 3 * t * t * (to[a] - p2[a]);
            }
            ahead = Unit(ahead, tip.toward);
            // A ring across it, turned as little as can be from the one before (no twist along the limb).
            std::array<float, 3> side = {last_side[0] - ahead[0] * (last_side[0] * ahead[0] + last_side[1] * ahead[1] + last_side[2] * ahead[2]),
                                         last_side[1] - ahead[1] * (last_side[0] * ahead[0] + last_side[1] * ahead[1] + last_side[2] * ahead[2]),
                                         last_side[2] - ahead[2] * (last_side[0] * ahead[0] + last_side[1] * ahead[1] + last_side[2] * ahead[2])};
            side = Unit(side, Unit({ahead[1], -ahead[0], 0.0f}, Unit({0.0f, ahead[2], -ahead[1]}, {1.0f, 0.0f, 0.0f})));
            last_side = side;
            const std::array<float, 3> up = {ahead[1] * side[2] - ahead[2] * side[1], ahead[2] * side[0] - ahead[0] * side[2], ahead[0] * side[1] - ahead[1] * side[0]};
            along += Distance(before, at) / std::max(2.0f * 3.14159265f * r0, 1e-4f);
            travelled += Distance(before, at);
            before = at;
            const float radius = r0 * (1.0f - 0.5f * t);
            for (int k = 0; k <= sides; k++) {
                const float angle = 2.0f * 3.14159265f * static_cast<float>(k) / static_cast<float>(sides);
                const std::array<float, 3> n = {side[0] * std::cos(angle) + up[0] * std::sin(angle), side[1] * std::cos(angle) + up[1] * std::sin(angle),
                                                side[2] * std::cos(angle) + up[2] * std::sin(angle)};
                limbs.positions.push_back({at[0] + n[0] * radius, at[1] + n[1] * radius, at[2] + n[2] * radius});
                limbs.normals.push_back(n);
                if (bark != nullptr) {
                    // Round it across the trunk's region; along it as densely as the trunk, there and back within the region, never past it.
                    const float span = bark->uv[3] - bark->uv[1];
                    const float gone = span > 0.0f ? std::fmod(travelled * bark->v_per_unit, 2.0f * span) : 0.0f;
                    const float up = gone < span ? gone : 2.0f * span - gone;
                    limbs.uvs.push_back({bark->uv[0] + (bark->uv[2] - bark->uv[0]) * static_cast<float>(k) / static_cast<float>(sides),
                                         bark->v_up ? bark->uv[1] + up : bark->uv[3] - up});
                    limbs.colours.push_back({bark->colour[0], bark->colour[1], bark->colour[2], 1.0f}); // the trunk's shading, so they meet as one
                } else {
                    limbs.uvs.push_back({static_cast<float>(k) / static_cast<float>(sides), along});
                }
                limbs.occlusion.push_back(0.45f + 0.35f * t); // deeper in the leaves towards the lobe
            }
        }
        const auto ring = static_cast<std::uint32_t>(sides + 1);
        for (int i = 0; i < steps; i++) {
            for (int k = 0; k < sides; k++) {
                const std::uint32_t a = first + static_cast<std::uint32_t>(i) * ring + static_cast<std::uint32_t>(k);
                const std::uint32_t b = a + 1;
                const std::uint32_t c = a + ring;
                const std::uint32_t d = c + 1;
                limbs.indices.insert(limbs.indices.end(), {a, c, b, b, c, d});
            }
        }
    }
    return limbs;
}

namespace {

// A tube of twelve sides, facing out, through rings (from either end), each standing off its ring by standoff, onto out: each ring's corners
// uv(its index, its share round), shaded with its ring's colour if shaded.
void AppendTube(data::pack_models::Primitive &out, std::span<const TrunkShape::Ring> rings, float standoff,
                const std::function<std::array<float, 2>(std::size_t, float)> &uv, bool shaded) {
    constexpr int kSides = 12;
    const auto    first = static_cast<std::uint32_t>(out.positions.size());
    std::array<float, 3> last_side{};
    for (std::size_t r = 0; r < rings.size(); r++) {
        const TrunkShape::Ring &ring = rings[r];
        const TrunkShape::Ring &below = rings[r == 0 ? 0 : r - 1];
        const TrunkShape::Ring &above = rings[std::min(r + 1, rings.size() - 1)];
        const std::array<float, 3> ahead = Unit({above.at[0] - below.at[0], above.at[1] - below.at[1], above.at[2] - below.at[2]}, {0.0f, 1.0f, 0.0f});
        // Across it, turned as little as can be from the ring below (no twist up it); the first level where it can be.
        const std::array<float, 3> seed = r == 0 ? (std::abs(ahead[1]) < 0.9f ? Cross({0.0f, 1.0f, 0.0f}, ahead) : std::array<float, 3>{1.0f, 0.0f, 0.0f}) : last_side;
        const float                along = seed[0] * ahead[0] + seed[1] * ahead[1] + seed[2] * ahead[2];
        const std::array<float, 3> side = Unit({seed[0] - ahead[0] * along, seed[1] - ahead[1] * along, seed[2] - ahead[2] * along}, {1.0f, 0.0f, 0.0f});
        last_side = side;
        const std::array<float, 3> round = Cross(ahead, side);
        const float                radius = ring.radius + standoff;
        for (int k = 0; k <= kSides; k++) {
            const float share = static_cast<float>(k) / static_cast<float>(kSides);
            const float angle = 6.2831853f * share;
            const std::array<float, 3> n = {side[0] * std::cos(angle) + round[0] * std::sin(angle), side[1] * std::cos(angle) + round[1] * std::sin(angle),
                                            side[2] * std::cos(angle) + round[2] * std::sin(angle)};
            out.positions.push_back({ring.at[0] + n[0] * radius, ring.at[1] + n[1] * radius, ring.at[2] + n[2] * radius});
            out.normals.push_back(n);
            out.uvs.push_back(uv(r, share));
            if (shaded) {
                out.colours.push_back(ring.colour);
            }
        }
    }
    constexpr auto ring_size = static_cast<std::uint32_t>(kSides + 1);
    for (std::uint32_t r = 0; r + 1 < rings.size(); r++) {
        for (std::uint32_t k = 0; k < static_cast<std::uint32_t>(kSides); k++) {
            const std::uint32_t a = first + r * ring_size + k;
            const std::uint32_t b = a + 1;
            const std::uint32_t c = a + ring_size;
            const std::uint32_t d = c + 1;
            out.indices.insert(out.indices.end(), {a, b, c, b, d, c}); // facing out: round from side to up turns clockwise seen down it
        }
    }
}

// How many times a tiling picture goes round a tube (TrunkTubes, TrunkMoss) a side of it tile units: a whole number, so it meets itself,
// as near its real size round the tube's mean girth as can be.
float TimesRound(const TrunkShape &trunk, float tile) {
    float girth = 0.0f;
    for (const TrunkShape::Ring &ring : trunk.rings) {
        girth += 6.2831853f * ring.radius;
    }
    return std::max(1.0f, std::round(girth / static_cast<float>(trunk.rings.size()) / tile));
}

// A tube's rings from its foot up (the end lower down first).
std::vector<TrunkShape::Ring> FootUp(const TrunkShape &trunk) {
    std::vector<TrunkShape::Ring> rings = trunk.rings;
    if (rings.front().at[1] > rings.back().at[1]) {
        std::ranges::reverse(rings);
    }
    return rings;
}

} // namespace

data::pack_models::Primitive TrunkTubes(std::span<const TrunkShape> trunks, const std::array<float, 4> &band, float tile, float tile_up) {
    data::pack_models::Primitive tube;
    // One mesh's colours all or none: shaded as the game shaded its parts, or lit as the game lights them as it draws.
    const bool shaded = std::ranges::all_of(trunks, &TrunkShape::shaded);
    for (const TrunkShape &trunk : trunks) {
        if (trunk.rings.size() < 2) {
            continue;
        }
        if (tile > 0.0f) {
            // Tiled: round it a whole number of times, up it by the way along it from the height its foot stands at (so a branch's bark
            // carries on about where its parent's is).
            const std::vector<TrunkShape::Ring> rings = FootUp(trunk);
            const float                         times = TimesRound(trunk, tile);
            std::vector<float>                  travelled = {rings.front().at[1]};
            for (std::size_t r = 1; r < rings.size(); r++) {
                travelled.push_back(travelled.back() + Distance(rings[r - 1].at, rings[r].at));
            }
            const float up = tile_up > 0.0f ? tile_up : tile;
            AppendTube(tube, rings, 0.0f, [&](std::size_t r, float share) { return std::array<float, 2>{share * times, travelled[r] / up}; }, shaded);
            continue;
        }
        // Up the picture from the foot: the band's way along from its end at the trunk's foot (where the part's bark is at its lower end there).
        const float low = trunk.along_u ? band[0] : band[1];
        const float high = trunk.along_u ? band[2] : band[3];
        const TrunkShape::Ring &bottom = trunk.rings.front().at[1] <= trunk.rings.back().at[1] ? trunk.rings.front() : trunk.rings.back();
        const TrunkShape::Ring &top = &bottom == &trunk.rings.front() ? trunk.rings.back() : trunk.rings.front();
        const bool  rising = top.along >= bottom.along;
        const auto  up = [&](float along) {
            const float share = high > low ? std::clamp((along - low) / (high - low), 0.0f, 1.0f) : 0.0f;
            return rising ? share : 1.0f - share;
        };
        AppendTube(tube, trunk.rings, 0.0f, [&](std::size_t r, float share) { return std::array<float, 2>{share, up(trunk.rings[r].along)}; }, shaded);
    }
    return tube;
}

data::pack_models::Primitive TrunkMoss(std::span<const TrunkShape> trunks, const MossSkirt &skirt, float tile) {
    data::pack_models::Primitive shell;
    if (!(skirt.height > 0.0f)) {
        return shell;
    }
    // Each tube's tree's foot: its own foot, lowered to the foot of any tube either of its ends stands against (a branch stub on its trunk, a branch
    // from its parent's ring), and theirs in turn; a piece may hold several trees, their feet at heights of their own (a slope).
    std::vector<std::vector<TrunkShape::Ring>> tubes;
    for (const TrunkShape &trunk : trunks) {
        tubes.push_back(trunk.rings.size() < 2 ? std::vector<TrunkShape::Ring>{} : FootUp(trunk));
    }
    std::vector<float> feet;
    for (const auto &rings : tubes) {
        feet.push_back(rings.empty() ? std::numeric_limits<float>::infinity() : rings.front().at[1]);
    }
    for (bool lowered = true; lowered;) {
        lowered = false;
        for (std::size_t t = 0; t < tubes.size(); t++) {
            for (std::size_t u = 0; u < tubes.size() && !tubes[t].empty(); u++) {
                if (u == t || !(feet[u] < feet[t])) {
                    continue;
                }
                // Either end of it (a stub drooping from its trunk has its lower end at its tip).
                const bool against = std::ranges::any_of(std::array{&tubes[t].front(), &tubes[t].back()}, [&](const TrunkShape::Ring *own) {
                    return std::ranges::any_of(tubes[u], [&](const TrunkShape::Ring &ring) {
                        return std::hypot(own->at[0] - ring.at[0], own->at[2] - ring.at[2]) < 2.0f * ring.radius + own->radius &&
                               std::abs(own->at[1] - ring.at[1]) < 2.0f * ring.radius + own->radius;
                    });
                });
                if (against) {
                    feet[t] = feet[u];
                    lowered = true;
                }
            }
        }
    }
    const bool shaded = std::ranges::all_of(trunks, &TrunkShape::shaded);
    for (std::size_t t = 0; t < trunks.size(); t++) {
        const TrunkShape &trunk = trunks[t];
        if (tubes[t].empty()) {
            continue;
        }
        const float foot = feet[t];
        const float top = foot + skirt.height;
        // Its rings under the skirt's top, the last cut where the tube crosses it.
        const std::vector<TrunkShape::Ring> &rings = tubes[t];
        std::vector<TrunkShape::Ring>       run;
        for (std::size_t r = 0; r < rings.size(); r++) {
            if (rings[r].at[1] <= top) {
                run.push_back(rings[r]);
                continue;
            }
            if (r > 0) {
                const TrunkShape::Ring &a = rings[r - 1];
                const TrunkShape::Ring &b = rings[r];
                const float             t = (top - a.at[1]) / (b.at[1] - a.at[1]);
                TrunkShape::Ring        cut = a;
                for (std::size_t i = 0; i < 3; i++) {
                    cut.at[i] = a.at[i] + (b.at[i] - a.at[i]) * t;
                }
                for (std::size_t i = 0; i < 4; i++) {
                    cut.colour[i] = a.colour[i] + (b.colour[i] - a.colour[i]) * t;
                }
                cut.radius = a.radius + (b.radius - a.radius) * t;
                run.push_back(cut);
            }
            break;
        }
        if (run.size() < 2) {
            continue;
        }
        const float times = tile > 0.0f ? TimesRound(trunk, tile) : 1.0f;
        AppendTube(shell, run, skirt.standoff,
                   [&](std::size_t r, float share) { return std::array<float, 2>{share * times, (run[r].at[1] - foot) / skirt.height}; }, shaded);
    }
    return shell;
}

// A trunk rule's parts as round tubes (Rule::trunk, TrunkTubes) in its model's first material, its bark tiled at its real size where its
// model says (its "bark_tile" marker); skirted in moss (TrunkMoss) where its model has a "moss" marker.
std::vector<StrandDraw> Trunks(const Made &made, std::span<const TrunkShape> trunks, const std::array<float, 4> &band) {
    std::vector<StrandDraw> out;
    if (!made.model || trunks.empty()) {
        return out;
    }
    const float                  tile = made.bark_tile.value_or(0.0f);
    data::pack_models::Primitive tube = TrunkTubes(trunks, band, tile, made.bark_tile_up.value_or(0.0f));
    for (const data::pack_models::Mesh &mesh : made.model->meshes) {
        if (!mesh.skin && made.model->nodes[mesh.node].name == "lod0" && !mesh.primitives.empty()) {
            tube.material = mesh.primitives.front().material;
            break;
        }
    }
    if (auto drawing = game::pack_model_draw::Extra(made.near, std::move(tube))) {
        out.push_back({.drawing = std::move(drawing), .leaves = false});
    }
    if (made.moss) {
        data::pack_models::Primitive shell = TrunkMoss(trunks, *made.moss, tile);
        shell.material = made.moss->material;
        if (auto drawing = game::pack_model_draw::Extra(made.near, std::move(shell))) {
            out.push_back({.drawing = std::move(drawing), .leaves = false});
        }
    }
    return out;
}

namespace {

// A smooth noise of a place, 0 to 1 (values at a lattice's corners, hashed, blended smoothly between): the same place the same everywhere.
float LatticeNoise(const std::array<float, 3> &p) {
    const auto hash = [](int x, int y, int z) {
        std::uint32_t h = static_cast<std::uint32_t>(x) * 73856093u ^ static_cast<std::uint32_t>(y) * 19349663u ^ static_cast<std::uint32_t>(z) * 83492791u;
        h ^= h >> 13;
        h *= 0x5bd1e995u;
        h ^= h >> 15;
        return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0xFFFFFFu);
    };
    const std::array<float, 3> f = {std::floor(p[0]), std::floor(p[1]), std::floor(p[2])};
    const std::array<int, 3>   i = {static_cast<int>(f[0]), static_cast<int>(f[1]), static_cast<int>(f[2])};
    std::array<float, 3>       t{};
    for (std::size_t k = 0; k < 3; k++) {
        const float x = p[k] - f[k];
        t[k] = x * x * (3.0f - 2.0f * x);
    }
    float value = 0.0f;
    for (int dz = 0; dz < 2; dz++) {
        for (int dy = 0; dy < 2; dy++) {
            for (int dx = 0; dx < 2; dx++) {
                const float w = (dx ? t[0] : 1.0f - t[0]) * (dy ? t[1] : 1.0f - t[1]) * (dz ? t[2] : 1.0f - t[2]);
                value += w * hash(i[0] + dx, i[1] + dy, i[2] + dz);
            }
        }
    }
    return value;
}

// A rock's ruggedness at a place, -1 to 1: broad bulges and hollows, sharp ridges between them, finer grain over all.
float Rugged(const std::array<float, 3> &p) {
    const auto at = [&](float scale, float offset) { return LatticeNoise({p[0] * scale + offset, p[1] * scale + offset * 1.7f, p[2] * scale - offset}); };
    const float broad = at(1.0f, 0.0f) * 2.0f - 1.0f;
    const float ridges = 1.0f - std::abs(at(2.3f, 11.0f) * 2.0f - 1.0f);
    const float grain = at(6.1f, 37.0f) * 2.0f - 1.0f;
    return std::clamp(0.55f * broad + 0.35f * (ridges * 2.0f - 1.0f) + 0.15f * grain, -1.0f, 1.0f);
}

} // namespace

// How far a part's facets are rounded towards a curve through its corners (Phong tessellation's alpha): a bark rule's trunks most of the
// way, round as trunks are; a rock's an eighth, so its facets stay a boulder's faces (most of the way made the forest's piles balls).
constexpr float kBarkRound = 0.6f;
constexpr float kRockRound = 0.12f;

// The angle, as its cosine, past which a rock's facets meet at an edge rather than shading into each other (25 degrees): a boulder's
// faces stay its own, its gentler bends smooth.
constexpr float kRockCrease = 0.906f;

// The world units a rock's picture covers along a side, its own uvs (RockMesh): 3 m, so a rock shows a part of the stone's patches.
constexpr float kRockTile = 30.0f;

// An overgrown rule's group is a sign only if its uvs span this much of its region each way (OvergrownMoss): a sign's board shows its
// lettering whole, where another part on the same picture (a torch's straps among Matataki's shop signs) shows a strip of it.
constexpr float kOvergrownWhole = 0.9f;


namespace {

// A part's corners' places as keys: the same place the same key, whichever triangle it's a corner of.
std::array<long, 3> PlaceKey(const std::array<float, 3> &p) {
    return {std::lround(p[0] * 100.0f), std::lround(p[1] * 100.0f), std::lround(p[2] * 100.0f)};
}

// A part (RockPart) made finer onto a mesh (RockMesh's and BarkMesh's): each triangle cut n by n, rounded towards its corners' tangent
// planes (Phong tessellation, by rounding), pushed along its smoothed normal by a rugged noise of its place (rugged of its size at most; 0
// none), wound to face the way its normals do, its normals smoothed over the new surface, across the game's triangles' edges only where
// they meet within crease (a cosine; -1 everywhere). Each point's uv from uv_of (its place before it's
// rounded, the game's uv there, the two axes across the game's triangle's face); its game uv kept in games where asked.
void AppendFiner(data::pack_models::Primitive &mesh, const RockPart &part, int n, bool shaded, float rugged, float rounding, float crease,
                 const std::function<std::array<float, 2>(const std::array<float, 3> &, const std::array<float, 2> &, const std::array<std::size_t, 2> &)> &uv_of,
                 std::vector<std::array<float, 2>> *games) {
    // Its size (its box's longest side) sets how rugged and how fine: rugged of it at most, its bulges a third of it across.
    std::array<float, 3> low = part.positions.front(), high = part.positions.front();
    for (const auto &p : part.positions) {
        for (std::size_t k = 0; k < 3; k++) {
            low[k] = std::min(low[k], p[k]);
            high[k] = std::max(high[k], p[k]);
        }
    }
    const float size = std::max({high[0] - low[0], high[1] - low[1], high[2] - low[2], 1e-3f});
    const float depth = size * rugged;
    const float scale = 3.0f / size;
    // Each corner's normal the mean of the part's normals at its place, so triangles meeting there push it alike.
    std::map<std::array<long, 3>, std::array<float, 3>> smooth;
    for (std::size_t v = 0; v < part.positions.size(); v++) {
        auto &sum = smooth[PlaceKey(part.positions[v])];
        for (std::size_t k = 0; k < 3; k++) {
            sum[k] += v < part.normals.size() ? part.normals[v][k] : 0.0f;
        }
    }
    const auto        first = static_cast<std::uint32_t>(mesh.positions.size());
    const std::size_t first_index = mesh.indices.size();
    std::vector<std::array<float, 3>> facing_of; // each new point's game triangle's way out, for creases
    for (std::size_t t = 0; t + 2 < part.positions.size(); t += 3) {
        const std::array<std::size_t, 3> c = {t, t + 1, t + 2};
        const auto &a = part.positions[c[0]], &b = part.positions[c[1]], &cc = part.positions[c[2]];
        const std::array<float, 3> face = Cross({b[0] - a[0], b[1] - a[1], b[2] - a[2]}, {cc[0] - a[0], cc[1] - a[1], cc[2] - a[2]});
        // The two axes across the axis the triangle faces most.
        const std::size_t facing = std::abs(face[0]) >= std::abs(face[1]) && std::abs(face[0]) >= std::abs(face[2]) ? 0 : std::abs(face[1]) >= std::abs(face[2]) ? 1 : 2;
        const std::array<std::size_t, 2> across = facing == 0 ? std::array<std::size_t, 2>{2, 1} : facing == 1 ? std::array<std::size_t, 2>{0, 2} : std::array<std::size_t, 2>{0, 1};
        std::array<std::array<float, 3>, 3> normal{};
        for (std::size_t k = 0; k < 3; k++) {
            normal[k] = Unit(smooth[PlaceKey(part.positions[c[k]])], {0.0f, 1.0f, 0.0f});
        }
        const auto base = static_cast<std::uint32_t>(mesh.positions.size());
        for (int i = 0; i <= n; i++) {
            for (int j = 0; j <= n - i; j++) {
                const float b1 = static_cast<float>(i) / static_cast<float>(n), b2 = static_cast<float>(j) / static_cast<float>(n);
                const float b0 = 1.0f - b1 - b2;
                std::array<float, 3> at{}, way{};
                std::array<float, 2> game{};
                std::array<float, 4> colour{};
                for (std::size_t k = 0; k < 3; k++) {
                    at[k] = b0 * part.positions[c[0]][k] + b1 * part.positions[c[1]][k] + b2 * part.positions[c[2]][k];
                    way[k] = b0 * normal[0][k] + b1 * normal[1][k] + b2 * normal[2][k];
                }
                for (std::size_t k = 0; k < 2; k++) {
                    game[k] = b0 * part.uvs[c[0]][k] + b1 * part.uvs[c[1]][k] + b2 * part.uvs[c[2]][k];
                }
                const std::array<float, 2> uv = uv_of(at, game, across);
                way = Unit(way, normal[0]);
                // Rounded (Phong tessellation): the point drawn towards each corner's tangent plane, by how near that corner it lies,
                // so the game's flat facets curve into a rounded form; this leaves the corners where they were (the push below moves
                // them too), and an edge's points depend on its own two corners alone, so neighbours agree.
                std::array<float, 3> round{};
                const std::array<float, 3> weight = {b0, b1, b2};
                for (std::size_t k = 0; k < 3; k++) {
                    const auto &p = part.positions[c[k]];
                    const float off = (at[0] - p[0]) * normal[k][0] + (at[1] - p[1]) * normal[k][1] + (at[2] - p[2]) * normal[k][2];
                    for (std::size_t d = 0; d < 3; d++) {
                        round[d] += weight[k] * (at[d] - off * normal[k][d]);
                    }
                }
                for (std::size_t d = 0; d < 3; d++) {
                    at[d] += rounding * (round[d] - at[d]);
                }
                const float push = depth > 0.0f ? depth * Rugged({at[0] * scale, at[1] * scale, at[2] * scale}) : 0.0f;
                mesh.positions.push_back({at[0] + way[0] * push, at[1] + way[1] * push, at[2] + way[2] * push});
                mesh.normals.push_back(way);
                mesh.uvs.push_back(uv);
                if (games) {
                    games->push_back(game);
                }
                if (shaded) {
                    for (std::size_t k = 0; k < 4; k++) {
                        colour[k] = b0 * part.colours[c[0]][k] + b1 * part.colours[c[1]][k] + b2 * part.colours[c[2]][k];
                    }
                    mesh.colours.push_back(colour);
                }
            }
        }
        // The grid's rows: row i has n - i + 1 points, from the triangle's first corner towards its second.
        const auto at = [&](int i, int j) {
            std::uint32_t index = base;
            for (int r = 0; r < i; r++) {
                index += static_cast<std::uint32_t>(n - r + 1);
            }
            return index + static_cast<std::uint32_t>(j);
        };
        // Wound to face the way its normals do: a triangle of the game's wound the other way would face in, and its face's normal would
        // cancel its neighbours' as they're smoothed.
        const bool inward = face[0] * (normal[0][0] + normal[1][0] + normal[2][0]) + face[1] * (normal[0][1] + normal[1][1] + normal[2][1]) +
                                face[2] * (normal[0][2] + normal[1][2] + normal[2][2]) < 0.0f;
        const std::array<float, 3> out = Unit(inward ? std::array<float, 3>{-face[0], -face[1], -face[2]} : face, normal[0]);
        facing_of.resize(mesh.positions.size() - first, out);
        const auto triangle = [&](std::uint32_t p, std::uint32_t q, std::uint32_t r) {
            mesh.indices.insert(mesh.indices.end(), inward ? std::initializer_list<std::uint32_t>{p, r, q} : std::initializer_list<std::uint32_t>{p, q, r});
        };
        for (int i = 0; i < n; i++) {
            for (int j = 0; j < n - i; j++) {
                triangle(at(i, j), at(i + 1, j), at(i, j + 1));
                if (j + 1 < n - i) {
                    triangle(at(i + 1, j), at(i + 1, j + 1), at(i, j + 1));
                }
            }
        }
    }
    // Normals over the new surface: each point's the mean of the faces round its place, wherever its copies are, of those whose game
    // triangle meets its own within crease.
    struct Face {
        std::array<float, 3> face;
        std::array<float, 3> facing;
    };
    std::map<std::array<long, 3>, std::vector<Face>> faces;
    for (std::size_t i = first_index; i + 2 < mesh.indices.size(); i += 3) {
        const auto &a = mesh.positions[mesh.indices[i]];
        const auto &b = mesh.positions[mesh.indices[i + 1]];
        const auto &cc = mesh.positions[mesh.indices[i + 2]];
        const std::array<float, 3> face = Cross({b[0] - a[0], b[1] - a[1], b[2] - a[2]}, {cc[0] - a[0], cc[1] - a[1], cc[2] - a[2]});
        for (const std::uint32_t v : {mesh.indices[i], mesh.indices[i + 1], mesh.indices[i + 2]}) {
            faces[PlaceKey(mesh.positions[v])].push_back({face, facing_of[v - first]});
        }
    }
    for (std::size_t i = first; i < mesh.positions.size(); i++) {
        const std::array<float, 3> &own = facing_of[i - first];
        std::array<float, 3>        sum{};
        for (const Face &f : faces[PlaceKey(mesh.positions[i])]) {
            if (crease <= -1.0f || f.facing[0] * own[0] + f.facing[1] * own[1] + f.facing[2] * own[2] >= crease) {
                for (std::size_t k = 0; k < 3; k++) {
                    sum[k] += f.face[k];
                }
            }
        }
        mesh.normals[i] = Unit(sum, mesh.normals[i]);
    }
}

// How rugged a rock is: a fourteenth of its size at most.
constexpr float kRockRugged = 1.0f / 14.0f;

// A bark rule's moss layer's picture (MossPlace), a skirt's: none past 0.85 of the way up it (MossLayer's reach), so no shell there; a
// point past that held a little below its top, so its texels aren't blended with the thick foot the picture wraps round to.
constexpr float kMossEnd = 0.85f;
constexpr float kMossTop = 0.95f;

} // namespace

data::pack_models::Primitive RockMesh(std::span<const RockPart> parts, int levels, float tile) {
    data::pack_models::Primitive mesh;
    const int  n = 1 << std::clamp(levels, 0, 4);
    const bool shaded = !parts.empty() && std::ranges::all_of(parts, [](const RockPart &part) { return !part.colours.empty(); });
    for (const RockPart &part : parts) {
        if (part.positions.size() < 3) {
            continue;
        }
        // Its own uvs: the triangle projected along the axis it faces most, a picture's side to tile units; else the game's.
        AppendFiner(mesh, part, n, shaded, kRockRugged, kRockRound, kRockCrease, [&](const std::array<float, 3> &at, const std::array<float, 2> &game, const std::array<std::size_t, 2> &across) {
            return tile > 0.0f ? std::array<float, 2>{at[across[0]] / tile, at[across[1]] / tile} : game;
        }, nullptr);
    }
    return mesh;
}

BarkMeshes BarkMesh(std::span<const RockPart> parts, int levels, float tile, const std::optional<MossPlace> &moss, float standoff) {
    BarkMeshes out;
    const int  n = 1 << std::clamp(levels, 0, 4);
    const bool shaded = !parts.empty() && std::ranges::all_of(parts, [](const RockPart &part) { return !part.colours.empty(); });
    tile = std::max(tile, 1e-3f);
    for (const RockPart &part : parts) {
        if (part.positions.size() < 3 || part.uvs.size() != part.positions.size()) {
            continue;
        }
        // How many units each way of the game's picture spans on it (the median over its triangles), and its uvs' spans.
        std::vector<float> per_u, per_v;
        std::array<float, 2> low = part.uvs.front(), high = part.uvs.front();
        for (const auto &uv : part.uvs) {
            for (std::size_t k = 0; k < 2; k++) {
                low[k] = std::min(low[k], uv[k]);
                high[k] = std::max(high[k], uv[k]);
            }
        }
        for (std::size_t t = 0; t + 2 < part.positions.size(); t += 3) {
            const auto &p0 = part.positions[t], &p1 = part.positions[t + 1], &p2 = part.positions[t + 2];
            const auto &w0 = part.uvs[t], &w1 = part.uvs[t + 1], &w2 = part.uvs[t + 2];
            const float du1 = w1[0] - w0[0], dv1 = w1[1] - w0[1], du2 = w2[0] - w0[0], dv2 = w2[1] - w0[1];
            const float det = du1 * dv2 - du2 * dv1;
            if (std::abs(det) < 1e-8f) {
                continue;
            }
            std::array<float, 3> along_u{}, along_v{};
            for (std::size_t k = 0; k < 3; k++) {
                const float e1 = p1[k] - p0[k], e2 = p2[k] - p0[k];
                along_u[k] = (e1 * dv2 - e2 * dv1) / det;
                along_v[k] = (e2 * du1 - e1 * du2) / det;
            }
            per_u.push_back(std::sqrt(along_u[0] * along_u[0] + along_u[1] * along_u[1] + along_u[2] * along_u[2]));
            per_v.push_back(std::sqrt(along_v[0] * along_v[0] + along_v[1] * along_v[1] + along_v[2] * along_v[2]));
        }
        if (per_u.empty()) {
            continue;
        }
        const auto median = [](std::vector<float> &values) {
            std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2), values.end());
            return values[values.size() / 2];
        };
        const std::array<float, 2> units = {median(per_u), median(per_v)};
        // A way that closes round the part (its seam: one place with uvs apart by over half the part's span that way) laid round it a
        // whole number of times, as near its real size as that allows, so the seam meets; another laid at its real size.
        std::array<bool, 2> closes{};
        std::map<std::array<long, 3>, std::array<float, 4>> spread_at; // each place's lowest and highest u and v
        for (std::size_t v = 0; v < part.positions.size(); v++) {
            const auto [found, made] = spread_at.try_emplace(PlaceKey(part.positions[v]), std::array<float, 4>{part.uvs[v][0], part.uvs[v][1], part.uvs[v][0], part.uvs[v][1]});
            auto &spread = found->second;
            for (std::size_t k = 0; k < 2; k++) {
                spread[k] = std::min(spread[k], part.uvs[v][k]);
                spread[k + 2] = std::max(spread[k + 2], part.uvs[v][k]);
            }
        }
        for (const auto &[place, spread] : spread_at) {
            for (std::size_t k = 0; k < 2; k++) {
                closes[k] = closes[k] || spread[k + 2] - spread[k] > 0.5f * (high[k] - low[k]);
            }
        }
        std::array<float, 2> times{}; // own uv per game uv, each way
        for (std::size_t k = 0; k < 2; k++) {
            const float span = high[k] - low[k];
            times[k] = closes[k] && span > 1e-6f ? std::max(1.0f, std::round(span * units[k] / tile)) / span : units[k] / tile;
        }
        const auto own = [&](const std::array<float, 2> &game) {
            return std::array<float, 2>{(game[0] - low[0]) * times[0], (game[1] - low[1]) * times[1]};
        };
        const auto first = static_cast<std::uint32_t>(out.bark.positions.size());
        const std::size_t first_index = out.bark.indices.size();
        std::vector<std::array<float, 2>> games;
        AppendFiner(out.bark, part, n, shaded, 0.0f, kBarkRound, -1.0f, [&](const std::array<float, 3> &, const std::array<float, 2> &game, const std::array<std::size_t, 2> &) {
            return own(game);
        }, &games);
        if (!moss || standoff <= 0.0f || std::abs(moss->edge - moss->thick) < 1e-6f) {
            continue;
        }
        // The moss: a shell standing off the bark where the game's picture has it, thick where the way's uv is thick, running out towards
        // edge either side; its picture along the moss's edge as the bark's other way, at the bark's size.
        const std::size_t way = moss->way_u ? 0 : 1;
        const auto        reach = [&](std::uint32_t v) { return std::abs(games[v - first][way] - moss->thick) / std::abs(moss->edge - moss->thick); };
        std::map<std::uint32_t, std::uint32_t> shell_of;
        for (std::size_t i = first_index; i + 2 < out.bark.indices.size(); i += 3) {
            const std::uint32_t corner[3] = {out.bark.indices[i], out.bark.indices[i + 1], out.bark.indices[i + 2]};
            if (std::min({reach(corner[0]), reach(corner[1]), reach(corner[2])}) >= kMossEnd) {
                continue;
            }
            for (const std::uint32_t v : corner) {
                const auto [found, made] = shell_of.try_emplace(v, static_cast<std::uint32_t>(out.moss.positions.size()));
                if (made) {
                    const auto &p = out.bark.positions[v];
                    const auto &normal = out.bark.normals[v];
                    out.moss.positions.push_back({p[0] + normal[0] * standoff, p[1] + normal[1] * standoff, p[2] + normal[2] * standoff});
                    out.moss.normals.push_back(normal);
                    const std::array<float, 2> bark_uv = out.bark.uvs[v];
                    out.moss.uvs.push_back({bark_uv[1 - way], std::min(reach(v), kMossTop)});
                    if (shaded) {
                        out.moss.colours.push_back(out.bark.colours[v]);
                    }
                }
                out.moss.indices.push_back(found->second);
            }
        }
    }
    return out;
}

data::pack_models::Primitive OvergrownMoss(std::span<const RockPart> parts, const std::array<float, 4> &region, float reach, float standoff) {
    data::pack_models::Primitive mesh;
    std::array<float, 2> low_uv = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    std::array<float, 2> high_uv = {std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};
    float                high_y = std::numeric_limits<float>::lowest();
    std::size_t          count = 0;
    for (const RockPart &part : parts) {
        for (std::size_t v = 0; v < part.positions.size(); v++) {
            high_y = std::max(high_y, part.positions[v][1]);
            for (std::size_t k = 0; k < 2 && v < part.uvs.size(); k++) {
                low_uv[k] = std::min(low_uv[k], part.uvs[v][k]);
                high_uv[k] = std::max(high_uv[k], part.uvs[v][k]);
            }
            count++;
        }
    }
    if (count < 3 || reach <= 0.0f || high_uv[0] - low_uv[0] < kOvergrownWhole * (region[2] - region[0]) ||
        high_uv[1] - low_uv[1] < kOvergrownWhole * (region[3] - region[1])) {
        return mesh;
    }
    // The way along it: its corners' longest spread across the ground (their principal axis), its picture laid along that at its size.
    std::array<float, 2> mean{};
    for (const RockPart &part : parts) {
        for (const auto &p : part.positions) {
            mean = {mean[0] + p[0] / static_cast<float>(count), mean[1] + p[2] / static_cast<float>(count)};
        }
    }
    float xx = 0.0f, xz = 0.0f, zz = 0.0f;
    for (const RockPart &part : parts) {
        for (const auto &p : part.positions) {
            const float dx = p[0] - mean[0], dz = p[2] - mean[1];
            xx += dx * dx;
            xz += dx * dz;
            zz += dz * dz;
        }
    }
    const float angle = 0.5f * std::atan2(2.0f * xz, xx - zz);
    const float way[2] = {std::cos(angle), std::sin(angle)};
    // Its middle across that way, from which a face looking up (its top) has its moss laid out to its edges.
    float middle = 0.0f;
    {
        float near_side = std::numeric_limits<float>::max(), far_side = std::numeric_limits<float>::lowest();
        for (const RockPart &part : parts) {
            for (const auto &p : part.positions) {
                const float across = -p[0] * way[1] + p[2] * way[0];
                near_side = std::min(near_side, across);
                far_side = std::max(far_side, across);
            }
        }
        middle = 0.5f * (near_side + far_side);
    }
    const bool  shaded = std::ranges::all_of(parts, [](const RockPart &part) { return part.colours.size() == part.positions.size(); });
    struct Point {
        std::array<float, 3> at;
        std::array<float, 4> colour;
        float                down;  // how far below the top, of the reach (its picture's v)
        float                along; // its picture's u
    };
    for (const RockPart &part : parts) {
        for (std::size_t t = 0; t + 2 < part.positions.size(); t += 3) {
            const auto &a = part.positions[t], &b = part.positions[t + 1], &c = part.positions[t + 2];
            std::array<float, 3> face = Cross({b[0] - a[0], b[1] - a[1], b[2] - a[2]}, {c[0] - a[0], c[1] - a[1], c[2] - a[2]});
            // Facing the way the game's normals do (a triangle of the game's may be wound the other way, as the rocks' are).
            std::array<float, 3> normals{};
            for (std::size_t k = 0; k < 3 && t + k < part.normals.size(); k++) {
                for (std::size_t d = 0; d < 3; d++) {
                    normals[d] += part.normals[t + k][d];
                }
            }
            const bool inward = face[0] * normals[0] + face[1] * normals[1] + face[2] * normals[2] < 0.0f;
            if (inward) {
                face = {-face[0], -face[1], -face[2]};
            }
            const std::array<float, 3> out = Unit(face, {0.0f, 1.0f, 0.0f});
            if (out[1] < -0.7f) {
                continue; // a face looking down (a board's underside): moss grows on the wood, not under it
            }
            // Its picture along the face's own level way (an end face's round its corner, not edge on) and down it from the top; a face
            // looking up (the top) laid along the group and out from its middle to its edges, thick on it.
            const bool                 up = out[1] > 0.7f;
            const std::array<float, 3> level = up ? std::array<float, 3>{way[0], 0.0f, way[1]} : Unit({out[2], 0.0f, -out[0]}, {way[0], 0.0f, way[1]});
            std::vector<Point> polygon;
            for (const std::size_t k : inward ? std::array<std::size_t, 3>{t, t + 2, t + 1} : std::array<std::size_t, 3>{t, t + 1, t + 2}) {
                const auto &p = part.positions[k];
                const float down = up ? std::abs(-p[0] * way[1] + p[2] * way[0] - middle) / reach : (high_y - p[1]) / reach;
                polygon.push_back({p, shaded ? part.colours[k] : std::array<float, 4>{1.0f, 1.0f, 1.0f, 1.0f}, down,
                                   (p[0] * level[0] + p[2] * level[2]) / reach});
            }
            // Cut where its picture's moss runs out (kMossEnd of the way down): the shell no further.
            std::vector<Point> kept;
            for (std::size_t k = 0; k < polygon.size(); k++) {
                const Point &p = polygon[k], &q = polygon[(k + 1) % polygon.size()];
                if (p.down <= kMossEnd) {
                    kept.push_back(p);
                }
                if ((p.down <= kMossEnd) != (q.down <= kMossEnd)) {
                    const float f = (kMossEnd - p.down) / (q.down - p.down);
                    Point cut{};
                    for (std::size_t d = 0; d < 3; d++) {
                        cut.at[d] = p.at[d] + (q.at[d] - p.at[d]) * f;
                    }
                    for (std::size_t d = 0; d < 4; d++) {
                        cut.colour[d] = p.colour[d] + (q.colour[d] - p.colour[d]) * f;
                    }
                    cut.down = kMossEnd;
                    cut.along = p.along + (q.along - p.along) * f;
                    kept.push_back(cut);
                }
            }
            if (kept.size() < 3) {
                continue;
            }
            const auto base = static_cast<std::uint32_t>(mesh.positions.size());
            for (const Point &p : kept) {
                mesh.positions.push_back({p.at[0] + out[0] * standoff, p.at[1] + out[1] * standoff, p.at[2] + out[2] * standoff});
                mesh.normals.push_back(out);
                mesh.uvs.push_back({p.along, p.down});
                if (shaded) {
                    mesh.colours.push_back(p.colour);
                }
            }
            for (std::size_t k = 1; k + 1 < kept.size(); k++) {
                mesh.indices.insert(mesh.indices.end(), {base, base + static_cast<std::uint32_t>(k), base + static_cast<std::uint32_t>(k + 1)});
            }
        }
    }
    return mesh;
}

data::pack_models::Primitive MatMoss(const RockPart &part, float standoff, bool from_high_v) {
    data::pack_models::Primitive mesh;
    if (part.positions.size() < 3 || part.uvs.size() != part.positions.size()) {
        return mesh;
    }
    std::array<float, 3> low = part.positions.front(), high = low;
    std::array<float, 2> mean{};
    for (const auto &p : part.positions) {
        for (std::size_t k = 0; k < 3; k++) {
            low[k] = std::min(low[k], p[k]);
            high[k] = std::max(high[k], p[k]);
        }
        mean = {mean[0] + p[0] / static_cast<float>(part.positions.size()), mean[1] + p[2] / static_cast<float>(part.positions.size())};
    }
    const float size = std::max({high[0] - low[0], high[1] - low[1], high[2] - low[2], 1e-3f});
    // A face lying flat: its picture along the part's longest spread across the ground (its corners' principal axis).
    float xx = 0.0f, xz = 0.0f, zz = 0.0f;
    for (const auto &p : part.positions) {
        const float dx = p[0] - mean[0], dz = p[2] - mean[1];
        xx += dx * dx;
        xz += dx * dz;
        zz += dz * dz;
    }
    const float                angle = 0.5f * std::atan2(2.0f * xz, xx - zz);
    const std::array<float, 3> along_flat = {std::cos(angle), 0.0f, std::sin(angle)};
    const bool                 shaded = part.colours.size() == part.positions.size();
    // Thick at whichever end of its picture's v lies higher (moss grows down from an eave, a wall's top, a roof's ridge): the game lays
    // these cards either way up. Across its own v, so a card showing part of the region is covered as the game's is.
    float low_v = part.uvs.front()[1], high_v = low_v;
    for (const auto &uv : part.uvs) {
        low_v = std::min(low_v, uv[1]);
        high_v = std::max(high_v, uv[1]);
    }
    if (high_v - low_v < 1e-6f) {
        return mesh;
    }
    float y_low = 0.0f, y_high = 0.0f;
    int   n_low = 0, n_high = 0;
    for (std::size_t v = 0; v < part.positions.size(); v++) {
        const float f = (part.uvs[v][1] - low_v) / (high_v - low_v);
        if (f < 0.25f) {
            y_low += part.positions[v][1];
            n_low++;
        } else if (f > 0.75f) {
            y_high += part.positions[v][1];
            n_high++;
        }
    }
    const bool thick_low = !from_high_v && n_low > 0 && n_high > 0 && y_low / static_cast<float>(n_low) > y_high / static_cast<float>(n_high);
    // Its picture across it at the same scale as down it: the world length its v span runs (the median over its triangles of the units a
    // unit of v spans), so the moss's cushions stay round on a wide card or a long run of them.
    std::vector<float> per_v;
    for (std::size_t t = 0; t + 2 < part.positions.size(); t += 3) {
        const auto &p0 = part.positions[t], &p1 = part.positions[t + 1], &p2 = part.positions[t + 2];
        const auto &w0 = part.uvs[t], &w1 = part.uvs[t + 1], &w2 = part.uvs[t + 2];
        const float du1 = w1[0] - w0[0], dv1 = w1[1] - w0[1], du2 = w2[0] - w0[0], dv2 = w2[1] - w0[1];
        const float det = du1 * dv2 - du2 * dv1;
        if (std::abs(det) < 1e-8f) {
            continue;
        }
        std::array<float, 3> along_v{};
        for (std::size_t k = 0; k < 3; k++) {
            along_v[k] = ((p2[k] - p0[k]) * du1 - (p1[k] - p0[k]) * du2) / det;
        }
        per_v.push_back(std::sqrt(along_v[0] * along_v[0] + along_v[1] * along_v[1] + along_v[2] * along_v[2]));
    }
    float across = size;
    if (!per_v.empty()) {
        std::nth_element(per_v.begin(), per_v.begin() + static_cast<std::ptrdiff_t>(per_v.size() / 2), per_v.end());
        across = std::max(per_v[per_v.size() / 2] * (high_v - low_v), 1e-3f);
    }
    const auto depth = [&](float v) { return thick_low ? (v - low_v) / (high_v - low_v) : (high_v - v) / (high_v - low_v); };
    struct Point {
        std::array<float, 3> at;
        std::array<float, 4> colour;
        float                down;
        float                along;
    };
    for (std::size_t t = 0; t + 2 < part.positions.size(); t += 3) {
        const auto &a = part.positions[t], &b = part.positions[t + 1], &c = part.positions[t + 2];
        std::array<float, 3> face = Cross({b[0] - a[0], b[1] - a[1], b[2] - a[2]}, {c[0] - a[0], c[1] - a[1], c[2] - a[2]});
        std::array<float, 3> normals{};
        for (std::size_t k = 0; k < 3 && t + k < part.normals.size(); k++) {
            for (std::size_t d = 0; d < 3; d++) {
                normals[d] += part.normals[t + k][d];
            }
        }
        const bool inward = face[0] * normals[0] + face[1] * normals[1] + face[2] * normals[2] < 0.0f;
        if (inward) {
            face = {-face[0], -face[1], -face[2]};
        }
        const std::array<float, 3> out = Unit(face, {0.0f, 1.0f, 0.0f});
        const std::array<float, 3> level = std::abs(out[1]) > 0.7f ? along_flat : Unit({out[2], 0.0f, -out[0]}, along_flat);
        std::vector<Point> polygon;
        for (const std::size_t k : inward ? std::array<std::size_t, 3>{t, t + 2, t + 1} : std::array<std::size_t, 3>{t, t + 1, t + 2}) {
            const auto &p = part.positions[k];
            polygon.push_back({p, shaded ? part.colours[k] : std::array<float, 4>{1.0f, 1.0f, 1.0f, 1.0f},
                               depth(part.uvs[k][1]), (p[0] * level[0] + p[1] * level[1] + p[2] * level[2]) / across});
        }
        // Cut where its picture's moss runs out.
        std::vector<Point> kept;
        for (std::size_t k = 0; k < polygon.size(); k++) {
            const Point &p = polygon[k], &q = polygon[(k + 1) % polygon.size()];
            if (p.down <= kMossEnd) {
                kept.push_back(p);
            }
            if ((p.down <= kMossEnd) != (q.down <= kMossEnd)) {
                const float f = (kMossEnd - p.down) / (q.down - p.down);
                Point cut{};
                for (std::size_t d = 0; d < 3; d++) {
                    cut.at[d] = p.at[d] + (q.at[d] - p.at[d]) * f;
                }
                for (std::size_t d = 0; d < 4; d++) {
                    cut.colour[d] = p.colour[d] + (q.colour[d] - p.colour[d]) * f;
                }
                cut.down = kMossEnd;
                cut.along = p.along + (q.along - p.along) * f;
                kept.push_back(cut);
            }
        }
        if (kept.size() < 3) {
            continue;
        }
        // On both its faces, each standing off its own side and lit its own way: the game draws its cards from either side, and many face
        // into the wall or roof they lie on (their moss there would sit inside it).
        for (const float side : {1.0f, -1.0f}) {
            const auto base = static_cast<std::uint32_t>(mesh.positions.size());
            for (const Point &p : kept) {
                mesh.positions.push_back({p.at[0] + side * out[0] * standoff, p.at[1] + side * out[1] * standoff, p.at[2] + side * out[2] * standoff});
                mesh.normals.push_back({side * out[0], side * out[1], side * out[2]});
                mesh.uvs.push_back({p.along, std::max(p.down, 0.0f)});
                if (shaded) {
                    mesh.colours.push_back(p.colour);
                }
            }
            for (std::size_t k = 1; k + 1 < kept.size(); k++) {
                const auto a = base + static_cast<std::uint32_t>(k), b = base + static_cast<std::uint32_t>(k + 1);
                mesh.indices.insert(mesh.indices.end(), side > 0.0f ? std::initializer_list<std::uint32_t>{base, a, b} : std::initializer_list<std::uint32_t>{base, b, a});
            }
        }
    }
    return mesh;
}

// A rock rule's parts made finer (Rule::rock, RockMesh), in its model's first material on their own uvs, a picture's side to 30 units (3 m).
std::vector<StrandDraw> Rocks(const Made &made, std::span<const RockPart> rocks) {
    std::vector<StrandDraw> out;
    if (!made.model || rocks.empty()) {
        return out;
    }
    data::pack_models::Primitive mesh = RockMesh(rocks, 2, kRockTile);
    for (const data::pack_models::Mesh &model_mesh : made.model->meshes) {
        if (!model_mesh.skin && made.model->nodes[model_mesh.node].name == "lod0" && !model_mesh.primitives.empty()) {
            mesh.material = model_mesh.primitives.front().material;
            break;
        }
    }
    if (auto drawing = game::pack_model_draw::Extra(made.near, std::move(mesh))) {
        out.push_back({.drawing = std::move(drawing), .leaves = false});
    }
    return out;
}

// An overgrown rule's group (Rule::overgrown, OvergrownMoss): its moss over the game's parts from their top down, as far as its model's
// "moss" marker's height, standing that marker's standoff off them, in its material.
std::vector<StrandDraw> Overgrown(const Made &made, std::span<const RockPart> parts, const std::array<float, 4> &region) {
    std::vector<StrandDraw> out;
    if (!made.model || parts.empty() || !made.moss) {
        return out;
    }
    data::pack_models::Primitive mesh = OvergrownMoss(parts, region, made.moss->height, made.moss->standoff);
    mesh.material = made.moss->material;
    if (!mesh.indices.empty()) {
        if (auto drawing = game::pack_model_draw::Extra(made.near, std::move(mesh))) {
            out.push_back({.drawing = std::move(drawing), .leaves = false});
        }
    }
    return out;
}

// A mat rule's parts (Rule::mat): each its model's moss in its place, laid as the game's picture runs (MatMoss), in one mesh, in the
// material and standing off as far as its "moss" marker says; the game's card not drawn.
std::vector<Card> FringeTufts(const RockPart &part) {
    std::vector<Card> out;
    const std::size_t n = part.positions.size();
    if (n < 3 || part.uvs.size() != n) {
        return out;
    }
    float low_v = part.uvs.front()[1], high_v = low_v;
    for (const auto &uv : part.uvs) {
        low_v = std::min(low_v, uv[1]);
        high_v = std::max(high_v, uv[1]);
    }
    if (high_v - low_v < 1e-6f) {
        return out;
    }
    // A hash of a place, 0 to 1, so the same card makes the same tufts each time it's built.
    const auto hash = [](const std::array<float, 3> &p, std::uint32_t salt) {
        std::uint32_t h = static_cast<std::uint32_t>(std::lround(p[0] * 8.0f)) * 73856093u ^ static_cast<std::uint32_t>(std::lround(p[1] * 8.0f)) * 19349663u ^
                          static_cast<std::uint32_t>(std::lround(p[2] * 8.0f)) * 83492791u ^ salt * 2654435761u;
        h ^= h >> 13;
        h *= 0x5bd1e995u;
        h ^= h >> 15;
        return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0xFFFFFFu);
    };
    // Each triangle on its own (a part may be a strip of cards round a pillar's foot or a wall's corner): its stretch of the dense edge (its
    // two corners nearest the part's highest v), the way its picture runs away from it (down its v) and the band's extent there.
    for (std::size_t t = 0; t + 2 < n; t += 3) {
        std::array<std::size_t, 3> dense{};
        std::size_t                count_dense = 0;
        for (std::size_t c = 0; c < 3; c++) {
            if (part.uvs[t + c][1] >= high_v - 0.15f * (high_v - low_v)) {
                dense[count_dense++] = t + c;
            }
        }
        if (count_dense < 2) {
            continue; // the other triangle of its card holds that stretch
        }
        const auto &p0 = part.positions[t], &p1 = part.positions[t + 1], &p2 = part.positions[t + 2];
        const float du1 = part.uvs[t + 1][0] - part.uvs[t][0], dv1 = part.uvs[t + 1][1] - part.uvs[t][1];
        const float du2 = part.uvs[t + 2][0] - part.uvs[t][0], dv2 = part.uvs[t + 2][1] - part.uvs[t][1];
        const float det = du1 * dv2 - du2 * dv1;
        if (std::abs(det) < 1e-9f) {
            continue;
        }
        std::array<float, 3> away{};
        for (std::size_t k = 0; k < 3; k++) {
            away[k] = -((p2[k] - p0[k]) * du1 - (p1[k] - p0[k]) * du2) / det;
        }
        const float per_v = std::sqrt(away[0] * away[0] + away[1] * away[1] + away[2] * away[2]);
        if (!(per_v > 1e-6f)) {
            continue;
        }
        away = {away[0] / per_v, away[1] / per_v, away[2] / per_v};
        const float extent = (high_v - low_v) * per_v;
        const bool  upright = std::abs(away[1]) > 0.7f;
        const float size = (upright ? kFringeUpright : kFringeFlat) * extent;
        // Its stretch: its two dense corners furthest apart.
        std::array<float, 3> a = part.positions[dense[0]], b = part.positions[dense[1]];
        for (std::size_t i = 0; i < count_dense; i++) {
            for (std::size_t j = i + 1; j < count_dense; j++) {
                if (Distance(part.positions[dense[i]], part.positions[dense[j]]) > Distance(a, b)) {
                    a = part.positions[dense[i]];
                    b = part.positions[dense[j]];
                }
            }
        }
        const float length = Distance(a, b);
        if (!(size > 0.0f) || !(length > 0.0f)) {
            continue;
        }
        const int rows = upright ? 1 : 2;
        for (int row = 0; row < rows; row++) {
            const float row_size = size * (row == 0 ? 1.0f : 0.7f);
            // As many as fit at kFringeSpacing, a short stretch's share by chance, so strips of short cards are as thick as long ones.
            const float wanted = length / (kFringeSpacing * size) * (row == 0 ? 1.0f : 0.5f); // the second row half as many as the first
            const std::array<float, 3> middle = {0.5f * (a[0] + b[0]), 0.5f * (a[1] + b[1]) + static_cast<float>(row), 0.5f * (a[2] + b[2])};
            const int count = static_cast<int>(std::floor(wanted + hash(middle, 5)));
            for (int i = 0; i < count; i++) {
                const std::array<float, 3> seed = {middle[0] + static_cast<float>(i), middle[1], middle[2]};
                const float                along = (static_cast<float>(i) + 0.5f + 0.6f * (hash(seed, 1) - 0.5f)) / static_cast<float>(count);
                const float                out_by = row == 0 ? 0.0f : 0.4f * extent * (0.8f + 0.4f * hash(seed, 2));
                std::array<float, 3>       foot{};
                for (std::size_t k = 0; k < 3; k++) {
                    foot[k] = a[k] + (b[k] - a[k]) * along + away[k] * out_by;
                }
                const float tall = row_size * (0.8f + 0.4f * hash(seed, 3));
                const float turn = 6.2831853f * hash(seed, 4);
                out.push_back({.from = foot, .to = {foot[0], foot[1] + tall, foot[2]}, .across = {std::cos(turn), 0.0f, std::sin(turn)}, .width = tall});
            }
        }
    }
    return out;
}

std::vector<StrandDraw> Mats(const Made &made, std::span<const RockPart> parts, bool from_high_v);

// A fringe rule's parts (Rule::fringe), the game's parts kept under what grows on them: a model with a "moss" marker its layer laid over
// them from their dense edge (Mats, the Demon Shaft's lichen); else its tufts along each (FringeTufts), all of a piece's in one mesh a
// primitive, as a strand rule's are drawn.
std::vector<StrandDraw> Fringes(const Made &made, std::span<const RockPart> parts) {
    if (made.moss) {
        return Mats(made, parts, true);
    }
    std::vector<Card> cards;
    for (const RockPart &part : parts) {
        const std::vector<Card> tufts = FringeTufts(part);
        cards.insert(cards.end(), tufts.begin(), tufts.end());
    }
    return Strands(made, cards);
}

std::vector<StrandDraw> Mats(const Made &made, std::span<const RockPart> parts, bool from_high_v) {
    std::vector<StrandDraw> out;
    if (!made.model || parts.empty() || !made.moss) {
        return out;
    }
    data::pack_models::Primitive mesh;
    for (const RockPart &part : parts) {
        const data::pack_models::Primitive one = MatMoss(part, made.moss->standoff, from_high_v);
        const auto base = static_cast<std::uint32_t>(mesh.positions.size());
        mesh.positions.insert(mesh.positions.end(), one.positions.begin(), one.positions.end());
        mesh.normals.insert(mesh.normals.end(), one.normals.begin(), one.normals.end());
        mesh.uvs.insert(mesh.uvs.end(), one.uvs.begin(), one.uvs.end());
        mesh.colours.insert(mesh.colours.end(), one.colours.begin(), one.colours.end());
        for (const std::uint32_t index : one.indices) {
            mesh.indices.push_back(base + index);
        }
    }
    if (!mesh.colours.empty() && mesh.colours.size() != mesh.positions.size()) {
        mesh.colours.clear(); // some parts shaded and some not: none
    }
    mesh.material = made.moss->material;
    if (!mesh.indices.empty()) {
        if (auto drawing = game::pack_model_draw::Extra(made.near, std::move(mesh))) {
            out.push_back({.drawing = std::move(drawing), .leaves = false});
        }
    }
    return out;
}

// A bark rule's parts made finer (Rule::bark, BarkMesh), in its model's first material on their own uvs at its bark's real size (its
// "bark_tile" marker), and its moss over them where the rule says the game's picture has it, in the material its "moss" marker names.
std::vector<StrandDraw> Barks(const Made &made, std::span<const RockPart> barks, const std::optional<MossPlace> &moss) {
    std::vector<StrandDraw> out;
    if (!made.model || barks.empty() || !made.bark_tile) {
        return out;
    }
    BarkMeshes meshes = BarkMesh(barks, 2, *made.bark_tile, made.moss ? moss : std::nullopt, made.moss ? made.moss->standoff : 0.0f);
    for (const data::pack_models::Mesh &model_mesh : made.model->meshes) {
        if (!model_mesh.skin && made.model->nodes[model_mesh.node].name == "lod0" && !model_mesh.primitives.empty()) {
            meshes.bark.material = model_mesh.primitives.front().material;
            break;
        }
    }
    if (auto drawing = game::pack_model_draw::Extra(made.near, std::move(meshes.bark))) {
        out.push_back({.drawing = std::move(drawing), .leaves = false});
    }
    if (made.moss && !meshes.moss.indices.empty()) {
        meshes.moss.material = made.moss->material;
        if (auto drawing = game::pack_model_draw::Extra(made.near, std::move(meshes.moss))) {
            out.push_back({.drawing = std::move(drawing), .leaves = false});
        }
    }
    return out;
}

void SetRules(std::vector<Rule> rules) {
    const std::scoped_lock guard(g_lock);
    g_rules = std::move(rules);
}

std::vector<Rule> Rules() {
    const std::scoped_lock guard(g_lock);
    return g_rules;
}

bool HasRules() {
    const std::scoped_lock guard(g_lock);
    return !g_rules.empty();
}

// A group of cards covering less than this share of its own footprint (seen from above) is rows of plants meeting at their ends (an L of
// them, a room's edges all round), not one plant (Regroup).
constexpr float kRowsCover = 0.5f;

// Groups of cards (each card's group, by index) that are rows meeting at their ends, cut into plants: each such group's cards gathered by
// where their middles stand on a grid of cells twice its height a side, a plant to a cell, so a corner's rows aren't fitted as one plant
// filling the room between them. A group whose cards cover its footprint (a crown, a hedge) stays whole, and so does one kept (an each_card
// rule's).
void Regroup(std::span<const Box> cards, std::vector<int> &group, const std::vector<bool> &keep) {
    constexpr int                           kGrid = 16;
    std::map<int, Box>                      boxes;
    std::map<int, std::vector<std::size_t>> members;
    for (std::size_t c = 0; c < cards.size(); c++) {
        boxes[group[c]].Merge(cards[c]);
        members[group[c]].push_back(c);
    }
    int next = static_cast<int>(cards.size()); // new groups' numbers past every card's
    for (const auto &[g, box] : boxes) {
        const float wide_x = box.high[0] - box.low[0];
        const float wide_z = box.high[2] - box.low[2];
        const float tall = box.high[1] - box.low[1];
        if (members[g].size() < 2 || keep[members[g].front()] || !(wide_x > 0.0f) || !(wide_z > 0.0f) || !(tall > 0.0f)) {
            continue;
        }
        std::array<bool, kGrid * kGrid> covered{};
        for (const std::size_t c : members[g]) {
            const auto cell = [&](float at, int axis, float wide) {
                return std::clamp(static_cast<int>((at - box.low[static_cast<std::size_t>(axis)]) / wide * kGrid), 0, kGrid - 1);
            };
            for (int x = cell(cards[c].low[0], 0, wide_x); x <= cell(cards[c].high[0], 0, wide_x); x++) {
                for (int z = cell(cards[c].low[2], 2, wide_z); z <= cell(cards[c].high[2], 2, wide_z); z++) {
                    covered[static_cast<std::size_t>(x * kGrid + z)] = true;
                }
            }
        }
        if (static_cast<float>(std::ranges::count(covered, true)) >= kRowsCover * kGrid * kGrid) {
            continue;
        }
        const float        side = 2.0f * tall;
        std::map<std::pair<int, int>, int> cell_group;
        for (const std::size_t c : members[g]) {
            const int x = static_cast<int>(std::floor((0.5f * (cards[c].low[0] + cards[c].high[0]) - box.low[0]) / side));
            const int z = static_cast<int>(std::floor((0.5f * (cards[c].low[2] + cards[c].high[2]) - box.low[2]) / side));
            const auto [found, made] = cell_group.try_emplace({x, z}, next);
            next += made ? 1 : 0;
            group[c] = found->second;
        }
    }
}

// An each_card rule's cards, from their triangles: two sharing an edge one card (a quad), else a triangle alone. Each card's ends the middles of
// its corners at its lowest v and at its highest; across, the way u grows along an end.
std::vector<Card> CardFrames(const render::Draw3DVisual &visual, std::span<const std::array<std::uint32_t, 3>> corners, std::span<const std::size_t> members) {
    const auto same = [&](std::uint32_t a, std::uint32_t b) {
        const float *p = visual.vertices[a].position;
        const float *q = visual.vertices[b].position;
        return a == b || std::abs(p[0] - q[0]) + std::abs(p[1] - q[1]) + std::abs(p[2] - q[2]) < 1e-4f;
    };
    std::vector<Card> out;
    std::vector<bool> used(members.size());
    for (std::size_t i = 0; i < members.size(); i++) {
        if (used[i]) {
            continue;
        }
        used[i] = true;
        std::vector<std::uint32_t> quad(corners[members[i]].begin(), corners[members[i]].end());
        for (std::size_t j = i + 1; j < members.size(); j++) {
            if (used[j]) {
                continue;
            }
            int                          shared = 0;
            std::uint32_t                other = 0;
            std::array<float, 2>         shared_v{};
            for (const std::uint32_t v : corners[members[j]]) {
                if (std::ranges::any_of(quad, [&](std::uint32_t q) { return same(q, v); })) {
                    if (shared < 2) {
                        shared_v[static_cast<std::size_t>(shared)] = visual.vertices[v].uv[1];
                    }
                    shared++;
                } else {
                    other = v;
                }
            }
            // Its own other half shares the card's diagonal (two corners at different v); the next card of a chain shares an end (the same v,
            // give or take a twentieth of the card's span of v, for a card mapped with a little shear).
            float low_v = std::numeric_limits<float>::max();
            float high_v = std::numeric_limits<float>::lowest();
            for (const std::uint32_t q : quad) {
                low_v = std::min(low_v, visual.vertices[q].uv[1]);
                high_v = std::max(high_v, visual.vertices[q].uv[1]);
            }
            if (shared == 2 && std::abs(shared_v[0] - shared_v[1]) > 0.05f * (high_v - low_v)) {
                quad.push_back(other);
                used[j] = true;
                break;
            }
        }
        std::ranges::sort(quad, {}, [&](std::uint32_t v) { return visual.vertices[v].uv[1]; });
        // A quad's two lowest; a lone triangle's end with two corners, low or high, whichever pair lies nearer in v.
        std::size_t low_count = quad.size() / 2;
        if (quad.size() == 3) {
            const float v0 = visual.vertices[quad[0]].uv[1];
            const float v1 = visual.vertices[quad[1]].uv[1];
            const float v2 = visual.vertices[quad[2]].uv[1];
            low_count = v1 - v0 < v2 - v1 ? 2 : 1;
        }
        Card              card;
        std::array<float, 3> from{};
        std::array<float, 3> to{};
        for (std::size_t k = 0; k < quad.size(); k++) {
            std::array<float, 3> &end = k < low_count ? from : to;
            const float           share = 1.0f / static_cast<float>(k < low_count ? low_count : quad.size() - low_count);
            for (int a = 0; a < 3; a++) {
                end[static_cast<std::size_t>(a)] += visual.vertices[quad[k]].position[a] * share;
            }
        }
        card.from = from;
        card.to = to;
        // Across: along the end with two corners, from its lower u to its higher.
        const std::size_t e0 = low_count == 2 ? 0 : 1;
        const auto       &a = visual.vertices[quad[e0]];
        const auto       &b = visual.vertices[quad[e0 + 1]];
        const bool        rising = b.uv[0] >= a.uv[0];
        std::array<float, 3> across = {b.position[0] - a.position[0], b.position[1] - a.position[1], b.position[2] - a.position[2]};
        if (!rising) {
            across = {-across[0], -across[1], -across[2]};
        }
        const float length = std::sqrt(across[0] * across[0] + across[1] * across[1] + across[2] * across[2]);
        if (length > 1e-6f) {
            card.across = {across[0] / length, across[1] / length, across[2] / length};
        }
        card.width = length;
        out.push_back(card);
    }
    return out;
}

std::vector<Pole> CardPoles(std::span<const std::array<float, 2>> rails, std::span<const std::array<float, 2>> posts, std::span<const Card> cards,
                            std::optional<std::array<float, 2>> sag) {
    std::vector<Pole> out;
    for (const Card &card : cards) {
        const std::array<float, 3> half = {card.across[0] * 0.5f * card.width, card.across[1] * 0.5f * card.width, card.across[2] * 0.5f * card.width};
        if (sag) {
            // From one of its high v end's corners to the other, down through its share of the way to its low v end's middle: a
            // parabola, in kSagSegments straight lengths.
            constexpr int kSagSegments = 8;
            const auto at = [&](float t) {
                std::array<float, 3> p{};
                for (std::size_t k = 0; k < 3; k++) {
                    const float a = card.to[k] - half[k];
                    const float b = card.to[k] + half[k];
                    p[k] = a + t * (b - a) + (*sag)[0] * (card.from[k] - card.to[k]) * 4.0f * t * (1.0f - t);
                }
                return p;
            };
            // Each length a radius longer at both ends, so where two meet at an angle the outside of the turn shows no notch.
            const float radius = (*sag)[1] * card.width;
            for (int i = 0; i < kSagSegments; i++) {
                std::array<float, 3> from = at(static_cast<float>(i) / kSagSegments);
                std::array<float, 3> to = at(static_cast<float>(i + 1) / kSagSegments);
                const float length = std::hypot(to[0] - from[0], to[1] - from[1], to[2] - from[2]);
                if (length > 1e-6f) {
                    for (std::size_t k = 0; k < 3; k++) {
                        const float step = (to[k] - from[k]) / length * radius;
                        from[k] -= step;
                        to[k] += step;
                    }
                }
                out.push_back({.from = from, .to = to, .radius = radius});
            }
        }
        for (const auto &[share, size] : rails) {
            const float off = share - 0.5f;
            out.push_back({.from = {card.from[0] + 2.0f * off * half[0], card.from[1] + 2.0f * off * half[1], card.from[2] + 2.0f * off * half[2]},
                           .to = {card.to[0] + 2.0f * off * half[0], card.to[1] + 2.0f * off * half[1], card.to[2] + 2.0f * off * half[2]},
                           .radius = size * card.width});
        }
        for (const auto &[share, size] : posts) {
            const std::array<float, 3> at = {card.from[0] + share * (card.to[0] - card.from[0]), card.from[1] + share * (card.to[1] - card.from[1]),
                                             card.from[2] + share * (card.to[2] - card.from[2])};
            Pole post{.from = {at[0] - half[0], at[1] - half[1], at[2] - half[2]}, .to = {at[0] + half[0], at[1] + half[1], at[2] + half[2]},
                      .radius = size * card.width};
            if (post.from[1] > post.to[1]) {
                std::swap(post.from, post.to);
            }
            // One post where two cards of a fence meet end to end, not two in one place.
            const bool standing = std::ranges::any_of(out, [&](const Pole &other) {
                return std::hypot(other.from[0] - post.from[0], other.from[1] - post.from[1], other.from[2] - post.from[2]) < post.radius;
            });
            if (!standing) {
                out.push_back(post);
            }
        }
    }
    return out;
}

std::optional<Pole> PoleOf(std::span<const std::array<float, 3>> corners) {
    if (corners.size() < 3) {
        return std::nullopt;
    }
    std::array<double, 3> mean{};
    for (const auto &c : corners) {
        for (std::size_t k = 0; k < 3; k++) {
            mean[k] += c[k] / static_cast<double>(corners.size());
        }
    }
    // Its longest way: its longest edge's, each edge nearly along it added in (a board's or a post's long edges lie exactly along it, where
    // its corners' spread leans with the faces it lacks).
    std::array<double, 3> axis{};
    double                longest = 0.0;
    const auto edge = [&](std::size_t t, int k) {
        const auto &a = corners[t * 3 + static_cast<std::size_t>(k)];
        const auto &b = corners[t * 3 + static_cast<std::size_t>((k + 1) % 3)];
        return std::array<double, 3>{static_cast<double>(b[0]) - a[0], static_cast<double>(b[1]) - a[1], static_cast<double>(b[2]) - a[2]};
    };
    // A face's diagonal (the edge two triangles lying in one plane share) isn't one of the part's edges.
    const std::size_t triangles = corners.size() / 3;
    const auto key = [&](const std::array<float, 3> &p) { return std::array<long, 3>{std::lround(p[0] * 100.0f), std::lround(p[1] * 100.0f), std::lround(p[2] * 100.0f)}; };
    const auto facing = [&](std::size_t t) {
        const auto a = edge(t, 0), b = edge(t, 1);
        std::array<double, 3> n = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        const double length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        return length > 1e-12 ? std::array<double, 3>{n[0] / length, n[1] / length, n[2] / length} : std::array<double, 3>{};
    };
    std::map<std::pair<std::array<long, 3>, std::array<long, 3>>, std::vector<std::size_t>> sharing;
    const auto edge_key = [&](std::size_t t, int k) {
        auto a = key(corners[t * 3 + static_cast<std::size_t>(k)]);
        auto b = key(corners[t * 3 + static_cast<std::size_t>((k + 1) % 3)]);
        return a < b ? std::pair{a, b} : std::pair{b, a};
    };
    for (std::size_t t = 0; t < triangles; t++) {
        for (int k = 0; k < 3; k++) {
            sharing[edge_key(t, k)].push_back(t);
        }
    }
    const auto diagonal = [&](std::size_t t, int k) {
        const std::vector<std::size_t> &shared = sharing[edge_key(t, k)];
        if (shared.size() != 2) {
            return false;
        }
        const auto a = facing(shared[0]), b = facing(shared[1]);
        return std::abs(a[0] * b[0] + a[1] * b[1] + a[2] * b[2]) > 0.999;
    };
    for (std::size_t t = 0; t < triangles; t++) {
        for (int k = 0; k < 3; k++) {
            if (diagonal(t, k)) {
                continue;
            }
            const auto e = edge(t, k);
            const double length = std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
            if (length > longest) {
                longest = length;
                axis = {e[0] / length, e[1] / length, e[2] / length};
            }
        }
    }
    if (!(longest > 1e-6)) {
        return std::nullopt;
    }
    std::array<double, 3> sum{};
    for (std::size_t t = 0; t < triangles; t++) {
        for (int k = 0; k < 3; k++) {
            if (diagonal(t, k)) {
                continue;
            }
            const auto e = edge(t, k);
            const double along = e[0] * axis[0] + e[1] * axis[1] + e[2] * axis[2];
            const double length = std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
            if (length > 1e-9 && std::abs(along) > 0.95 * length) {
                const double sign = along < 0.0 ? -1.0 : 1.0;
                sum = {sum[0] + sign * e[0], sum[1] + sign * e[1], sum[2] + sign * e[2]};
            }
        }
    }
    const double sum_length = std::sqrt(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
    axis = {sum[0] / sum_length, sum[1] / sum_length, sum[2] / sum_length};
    // Upright poles from the ground up, level ones as they come.
    if (axis[1] < -1e-6) {
        axis = {-axis[0], -axis[1], -axis[2]};
    }
    // Its two other ways, square to it and to each other: the facing of its largest side (a face lying along it), so a post turned about
    // its own length is as thick whichever way it's turned; else level and the world's up across it.
    std::array<double, 3> u{};
    double                largest = 0.0;
    for (std::size_t t = 0; t < triangles; t++) {
        const auto a = edge(t, 0), b = edge(t, 1);
        const std::array<double, 3> n = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        const double area = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (area > largest && std::abs(n[0] * axis[0] + n[1] * axis[1] + n[2] * axis[2]) < 0.2 * area) {
            largest = area;
            const double along = (n[0] * axis[0] + n[1] * axis[1] + n[2] * axis[2]) / area;
            u = {n[0] / area - along * axis[0], n[1] / area - along * axis[1], n[2] / area - along * axis[2]};
        }
    }
    double u_length = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    if (!(u_length > 1e-6)) {
        const std::array<double, 3> helper = std::abs(axis[1]) < 0.9 ? std::array<double, 3>{0.0, 1.0, 0.0} : std::array<double, 3>{1.0, 0.0, 0.0};
        u = {helper[1] * axis[2] - helper[2] * axis[1], helper[2] * axis[0] - helper[0] * axis[2], helper[0] * axis[1] - helper[1] * axis[0]};
        u_length = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    }
    u = {u[0] / u_length, u[1] / u_length, u[2] / u_length};
    const std::array<double, 3> w = {axis[1] * u[2] - axis[2] * u[1], axis[2] * u[0] - axis[0] * u[2], axis[0] * u[1] - axis[1] * u[0]};
    double low_t = 1e30, high_t = -1e30, low_u = 1e30, high_u = -1e30, low_w = 1e30, high_w = -1e30;
    for (const auto &c : corners) {
        const std::array<double, 3> d = {c[0] - mean[0], c[1] - mean[1], c[2] - mean[2]};
        const double t = d[0] * axis[0] + d[1] * axis[1] + d[2] * axis[2];
        const double s = d[0] * u[0] + d[1] * u[1] + d[2] * u[2];
        const double r = d[0] * w[0] + d[1] * w[1] + d[2] * w[2];
        low_t = std::min(low_t, t), high_t = std::max(high_t, t);
        low_u = std::min(low_u, s), high_u = std::max(high_u, s);
        low_w = std::min(low_w, r), high_w = std::max(high_w, r);
    }
    if (!(high_t - low_t > 1e-4)) {
        return std::nullopt;
    }
    // Its middle across, where the corners' box across is centred (a board's three faces lean its mean to one side).
    const double mid_u = 0.5 * (low_u + high_u);
    const double mid_w = 0.5 * (low_w + high_w);
    Pole pole;
    for (std::size_t k = 0; k < 3; k++) {
        const double centre = mean[k] + mid_u * u[k] + mid_w * w[k];
        pole.from[k] = static_cast<float>(centre + low_t * axis[k]);
        pole.to[k] = static_cast<float>(centre + high_t * axis[k]);
    }
    pole.radius = static_cast<float>(0.25 * ((high_u - low_u) + (high_w - low_w)));
    return pole;
}

// A poles rule's parts (Rule::poles), from their triangles: those sharing a corner's place one part, each its pole (PoleOf).
std::vector<Pole> PoleParts(const render::Draw3DVisual &visual, std::span<const std::array<std::uint32_t, 3>> corners, std::span<const std::size_t> members) {
    std::vector<std::size_t> part(members.size());
    std::iota(part.begin(), part.end(), std::size_t{0});
    const auto root = [&](std::size_t i) {
        while (part[i] != i) {
            i = part[i] = part[part[i]];
        }
        return i;
    };
    const auto place = [&](std::uint32_t v) {
        const float *p = visual.vertices[v].position;
        return std::array<long, 3>{std::lround(p[0] * 100.0f), std::lround(p[1] * 100.0f), std::lround(p[2] * 100.0f)};
    };
    std::map<std::array<long, 3>, std::size_t> first_at;
    for (std::size_t i = 0; i < members.size(); i++) {
        for (const std::uint32_t v : corners[members[i]]) {
            const auto [found, made] = first_at.try_emplace(place(v), i);
            if (!made) {
                part[root(i)] = root(found->second);
            }
        }
    }
    std::map<std::size_t, std::vector<std::array<float, 3>>> of_part;
    for (std::size_t i = 0; i < members.size(); i++) {
        for (const std::uint32_t v : corners[members[i]]) {
            const float *p = visual.vertices[v].position;
            of_part[root(i)].push_back({p[0], p[1], p[2]});
        }
    }
    std::vector<Pole> out;
    for (const auto &[root_of, points] : of_part) {
        if (const std::optional<Pole> pole = PoleOf(points)) {
            out.push_back(*pole);
        }
    }
    return out;
}

// How closely a trunk part's bark must follow its axis (the correlation of its uvs' one way with the place along it): the game's trunks,
// their bark laid straight up them, 0.99 and more.
constexpr double kTrunkFollows = 0.8;

std::optional<TrunkShape> TrunkOf(std::span<const std::array<float, 3>> corners, std::span<const std::array<float, 2>> uvs,
                                  std::span<const std::array<float, 4>> colours) {
    const std::optional<Pole> pole = PoleOf(corners);
    if (!pole || !(pole->radius > 0.0f) || uvs.size() != corners.size() || (!colours.empty() && colours.size() != corners.size())) {
        return std::nullopt;
    }
    const std::array<float, 3> way = {pole->to[0] - pole->from[0], pole->to[1] - pole->from[1], pole->to[2] - pole->from[2]};
    const float length = std::sqrt(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
    const std::array<float, 3> axis = {way[0] / length, way[1] / length, way[2] / length};
    std::vector<float> ts(corners.size());
    for (std::size_t i = 0; i < corners.size(); i++) {
        const std::array<float, 3> d = {corners[i][0] - pole->from[0], corners[i][1] - pole->from[1], corners[i][2] - pole->from[2]};
        ts[i] = std::clamp((d[0] * axis[0] + d[1] * axis[1] + d[2] * axis[2]) / length, 0.0f, 1.0f);
    }
    TrunkShape shape;
    shape.shaded = !colours.empty();
    // Which of the picture's ways follows the axis: the one its uvs change with most along it.
    const auto follows = [&](std::size_t k) {
        double mt = 0.0, mu = 0.0;
        for (std::size_t i = 0; i < corners.size(); i++) {
            mt += ts[i];
            mu += uvs[i][k];
        }
        mt /= static_cast<double>(corners.size());
        mu /= static_cast<double>(corners.size());
        double tu = 0.0, tt = 0.0, uu = 0.0;
        for (std::size_t i = 0; i < corners.size(); i++) {
            tu += (ts[i] - mt) * (uvs[i][k] - mu);
            tt += (ts[i] - mt) * (ts[i] - mt);
            uu += (uvs[i][k] - mu) * (uvs[i][k] - mu);
        }
        return tt > 0.0 && uu > 0.0 ? std::abs(tu) / std::sqrt(tt * uu) : 0.0;
    };
    // A part whose bark follows neither way along its axis isn't a trunk read right (a stub shorter than it's wide, its axis across it; a
    // trunk and a branch joined in one part): left as the game drew it.
    const double along_u = follows(0), along_v = follows(1);
    if (std::max(along_u, along_v) < kTrunkFollows) {
        return std::nullopt;
    }
    shape.along_u = along_u >= along_v;
    const std::size_t along_k = shape.along_u ? 0 : 1;
    // Rings as far apart as it's thick, at least three, at most a dozen.
    const int rings = std::clamp(static_cast<int>(std::lround(length / std::max(2.0f * pole->radius, 1e-3f))) + 1, 3, 12);
    const auto ring_of = [&](std::size_t i) { return static_cast<std::size_t>(std::lround(ts[i] * static_cast<float>(rings - 1))); };
    struct Sum {
        std::array<double, 3> at{};
        std::array<double, 4> colour{};
        double                along = 0.0;
        int                   count = 0;
    };
    std::vector<Sum> sums(static_cast<std::size_t>(rings));
    for (std::size_t i = 0; i < corners.size(); i++) {
        Sum &sum = sums[ring_of(i)];
        for (std::size_t k = 0; k < 3; k++) {
            sum.at[k] += corners[i][k];
        }
        for (std::size_t k = 0; k < 4; k++) {
            sum.colour[k] += colours.empty() ? 1.0 : colours[i][k];
        }
        sum.along += uvs[i][along_k];
        sum.count++;
    }
    // Each ring's middle (its corners' mean) and its radius (their mean distance from the axis through that middle); a ring no corner is
    // nearest takes its neighbours' between them.
    std::vector<std::optional<TrunkShape::Ring>> found(static_cast<std::size_t>(rings));
    for (std::size_t r = 0; r < found.size(); r++) {
        const Sum &sum = sums[r];
        if (sum.count == 0) {
            continue;
        }
        TrunkShape::Ring ring;
        for (std::size_t k = 0; k < 3; k++) {
            ring.at[k] = static_cast<float>(sum.at[k] / sum.count);
        }
        for (std::size_t k = 0; k < 4; k++) {
            ring.colour[k] = static_cast<float>(sum.colour[k] / sum.count);
        }
        ring.colour[3] = 1.0f;
        ring.along = static_cast<float>(sum.along / sum.count);
        double distance = 0.0;
        for (std::size_t i = 0; i < corners.size(); i++) {
            if (ring_of(i) != r) {
                continue;
            }
            const std::array<double, 3> off = {corners[i][0] - ring.at[0], corners[i][1] - ring.at[1], corners[i][2] - ring.at[2]};
            const double                along = off[0] * axis[0] + off[1] * axis[1] + off[2] * axis[2];
            distance += std::sqrt(std::max(0.0, off[0] * off[0] + off[1] * off[1] + off[2] * off[2] - along * along));
        }
        ring.radius = std::max(static_cast<float>(distance / sum.count), 0.05f * pole->radius);
        found[r] = ring;
    }
    for (int r = 0; r < rings; r++) {
        if (found[static_cast<std::size_t>(r)]) {
            shape.rings.push_back(*found[static_cast<std::size_t>(r)]);
            continue;
        }
        int below = r - 1, above = r + 1;
        while (below >= 0 && !found[static_cast<std::size_t>(below)]) below--;
        while (above < rings && !found[static_cast<std::size_t>(above)]) above++;
        if (below < 0 && above >= rings) {
            return std::nullopt;
        }
        const TrunkShape::Ring &a = found[static_cast<std::size_t>(below >= 0 ? below : above)].value();
        const TrunkShape::Ring &b = found[static_cast<std::size_t>(above < rings ? above : below)].value();
        const float share = below >= 0 && above < rings ? static_cast<float>(r - below) / static_cast<float>(above - below) : 0.0f;
        TrunkShape::Ring ring;
        for (std::size_t k = 0; k < 3; k++) {
            ring.at[k] = a.at[k] + share * (b.at[k] - a.at[k]);
        }
        for (std::size_t k = 0; k < 4; k++) {
            ring.colour[k] = a.colour[k] + share * (b.colour[k] - a.colour[k]);
        }
        ring.radius = a.radius + share * (b.radius - a.radius);
        ring.along = a.along + share * (b.along - a.along);
        shape.rings.push_back(ring);
    }
    return shape;
}

float ForkHeight(std::span<const std::array<float, 3>> corners) {
    if (corners.size() < 3) {
        return std::numeric_limits<float>::infinity();
    }
    float low = std::numeric_limits<float>::max(), high = std::numeric_limits<float>::lowest();
    for (const auto &p : corners) {
        low = std::min(low, p[1]);
        high = std::max(high, p[1]);
    }
    const auto place = [](const std::array<float, 3> &p) {
        return std::array<long, 3>{std::lround(p[0] * 100.0f), std::lround(p[1] * 100.0f), std::lround(p[2] * 100.0f)};
    };
    using Edge = std::array<long, 6>;
    const auto edge = [&](const std::array<float, 3> &a, const std::array<float, 3> &b) {
        const auto pa = place(a), pb = place(b);
        return pa < pb ? Edge{pa[0], pa[1], pa[2], pb[0], pb[1], pb[2]} : Edge{pb[0], pb[1], pb[2], pa[0], pa[1], pa[2]};
    };
    constexpr int kLevels = 32;
    for (int level = 2; level < kLevels - 1; level++) {
        const float y = low + (high - low) * static_cast<float>(level) / static_cast<float>(kLevels);
        // The edges crossing the level, each triangle across it joining its two: a ring for each loop they make.
        std::map<Edge, Edge> parent;
        const std::function<Edge(const Edge &)> root = [&](const Edge &e) {
            Edge &up = parent[e];
            if (up == e) {
                return e;
            }
            up = root(up);
            return up;
        };
        for (std::size_t t = 0; t + 2 < corners.size(); t += 3) {
            std::vector<Edge> crossing;
            for (std::size_t k = 0; k < 3; k++) {
                const auto &a = corners[t + k], &b = corners[t + (k + 1) % 3];
                if ((a[1] < y) != (b[1] < y)) {
                    crossing.push_back(edge(a, b));
                }
            }
            for (const Edge &e : crossing) {
                parent.try_emplace(e, e);
            }
            if (crossing.size() == 2) {
                parent[root(crossing[0])] = root(crossing[1]);
            }
        }
        std::set<Edge> rings;
        for (const auto &[e, up] : parent) {
            rings.insert(root(e));
        }
        if (rings.size() > 1) {
            return low + (high - low) * static_cast<float>(level - 1) / static_cast<float>(kLevels);
        }
    }
    return std::numeric_limits<float>::infinity();
}

// How far up a stood trunk (TrunkBranches) its foot curves back over the game's, a share of its height, and how far under the part's lowest
// corner it reaches, a share of its foot's radius.
constexpr float kFootCurve = 0.35f;
constexpr float kFootSink = 0.05f;

std::vector<TrunkShape> TrunkBranches(std::span<const std::array<float, 3>> corners, std::span<const std::array<float, 2>> uvs,
                                      std::span<const std::array<float, 4>> colours) {
    std::vector<TrunkShape> out;
    if (corners.size() < 3 || uvs.size() != corners.size() || (!colours.empty() && colours.size() != corners.size())) {
        return out;
    }
    float low = std::numeric_limits<float>::max(), high = std::numeric_limits<float>::lowest();
    for (const auto &p : corners) {
        low = std::min(low, p[1]);
        high = std::max(high, p[1]);
    }
    if (!(high > low)) {
        return out;
    }
    // The bark's way along it: the uv that changes with height.
    double my = 0, mu = 0, mv = 0;
    for (std::size_t i = 0; i < corners.size(); i++) {
        my += corners[i][1], mu += uvs[i][0], mv += uvs[i][1];
    }
    const auto count = static_cast<double>(corners.size());
    my /= count, mu /= count, mv /= count;
    double yu = 0, yv = 0, yy = 0, uu = 0, vv = 0;
    for (std::size_t i = 0; i < corners.size(); i++) {
        const double dy = corners[i][1] - my, du = uvs[i][0] - mu, dv = uvs[i][1] - mv;
        yu += dy * du, yv += dy * dv, yy += dy * dy, uu += du * du, vv += dv * dv;
    }
    const bool        along_u = std::abs(yu) / std::sqrt(std::max(yy * uu, 1e-12)) >= std::abs(yv) / std::sqrt(std::max(yy * vv, 1e-12));
    const std::size_t along_k = along_u ? 0 : 1;
    const auto        place = [](const std::array<float, 3> &p) {
        return std::array<long, 3>{std::lround(p[0] * 100.0f), std::lround(p[1] * 100.0f), std::lround(p[2] * 100.0f)};
    };
    using Edge = std::array<long, 6>;
    constexpr int kLevels = 16;
    // Each cut's rings, from just over its foot to just under its top (a cut exactly through a ring of corners finds each one twice).
    std::vector<std::vector<TrunkShape::Ring>> levels(kLevels);
    for (int level = 0; level < kLevels; level++) {
        const float y = low + (high - low) * (0.02f + 0.96f * static_cast<float>(level) / static_cast<float>(kLevels - 1));
        struct Crossing {
            std::array<float, 3> at;
            float                along;
            std::array<float, 4> colour;
        };
        std::map<Edge, Crossing> crossings;
        std::map<Edge, int>      crossed_by; // how many triangles across the cut share it: two on a closed ring
        std::map<Edge, Edge>     parent;
        const std::function<Edge(const Edge &)> root = [&](const Edge &e) {
            Edge &up = parent[e];
            return up == e ? e : (up = root(up));
        };
        for (std::size_t t = 0; t + 2 < corners.size(); t += 3) {
            std::vector<Edge> crossing;
            for (std::size_t k = 0; k < 3; k++) {
                const std::size_t a = t + k, b = t + (k + 1) % 3;
                if ((corners[a][1] < y) == (corners[b][1] < y)) {
                    continue;
                }
                const auto pa = place(corners[a]), pb = place(corners[b]);
                const Edge e = pa < pb ? Edge{pa[0], pa[1], pa[2], pb[0], pb[1], pb[2]} : Edge{pb[0], pb[1], pb[2], pa[0], pa[1], pa[2]};
                const float s = (y - corners[a][1]) / (corners[b][1] - corners[a][1]);
                Crossing found{.at = {corners[a][0] + s * (corners[b][0] - corners[a][0]), y, corners[a][2] + s * (corners[b][2] - corners[a][2])},
                               .along = uvs[a][along_k] + s * (uvs[b][along_k] - uvs[a][along_k]),
                               .colour = {1.0f, 1.0f, 1.0f, 1.0f}};
                for (std::size_t c = 0; c < 4 && !colours.empty(); c++) {
                    found.colour[c] = colours[a][c] + s * (colours[b][c] - colours[a][c]);
                }
                crossings.try_emplace(e, found);
                crossed_by[e]++;
                parent.try_emplace(e, e);
                crossing.push_back(e);
            }
            if (crossing.size() == 2) {
                parent[root(crossing[0])] = root(crossing[1]);
            }
        }
        std::map<Edge, std::vector<const Crossing *>> loops;
        std::set<Edge>                               open;
        for (const auto &[e, crossing] : crossings) {
            loops[root(e)].push_back(&crossing);
            if (crossed_by[e] != 2) {
                open.insert(root(e));
            }
        }
        for (const auto &[loop, points] : loops) {
            // Only a closed ring: a branch lying near level, or an open tip cut aslant, is crossed in long open chains, no girth to read.
            if (points.size() < 3 || open.contains(loop)) {
                continue;
            }
            TrunkShape::Ring ring;
            std::array<double, 4> colour{};
            double along = 0.0;
            for (const Crossing *p : points) {
                for (std::size_t k = 0; k < 3; k++) {
                    ring.at[k] += p->at[k] / static_cast<float>(points.size());
                }
                along += p->along;
                for (std::size_t c = 0; c < 4; c++) {
                    colour[c] += p->colour[c];
                }
            }
            double distance = 0.0;
            for (const Crossing *p : points) {
                distance += std::hypot(p->at[0] - ring.at[0], p->at[2] - ring.at[2]);
            }
            ring.radius = static_cast<float>(distance / static_cast<double>(points.size()));
            ring.along = static_cast<float>(along / static_cast<double>(points.size()));
            for (std::size_t c = 0; c < 4; c++) {
                ring.colour[c] = static_cast<float>(colour[c] / static_cast<double>(points.size()));
            }
            ring.colour[3] = 1.0f;
            levels[static_cast<std::size_t>(level)].push_back(ring);
        }
    }
    // Each ring linked to the nearest of the cut below; a ring the only one linked to its parent carries on its tube, else starts a branch
    // there, from its parent's ring.
    std::vector<std::vector<int>> tube_of(kLevels);
    std::vector<bool>             branch; // each tube: one starting from another's ring, not from the part's foot
    std::vector<int>              begun;  // each tube: the cut it starts at
    for (int level = 0; level < kLevels; level++) {
        auto &rings = levels[static_cast<std::size_t>(level)];
        tube_of[static_cast<std::size_t>(level)].assign(rings.size(), -1);
        std::vector<int> link(rings.size(), -1);
        std::map<int, int> children;
        if (level > 0) {
            const auto &below = levels[static_cast<std::size_t>(level - 1)];
            for (std::size_t r = 0; r < rings.size(); r++) {
                float nearest = std::numeric_limits<float>::max();
                for (std::size_t b = 0; b < below.size(); b++) {
                    const float d = std::hypot(rings[r].at[0] - below[b].at[0], rings[r].at[2] - below[b].at[2]);
                    if (d < nearest) {
                        nearest = d;
                        link[r] = static_cast<int>(b);
                    }
                }
                if (link[r] >= 0) {
                    children[link[r]]++;
                }
            }
        }
        for (std::size_t r = 0; r < rings.size(); r++) {
            const int from = link[r];
            if (from >= 0) {
                // A cut across a leaning branch is an ellipse, as long the way it leans as its width over the lean's cosine: its girth back
                // from the mean distance, by the slant up from its parent's ring.
                const auto &below = levels[static_cast<std::size_t>(level - 1)][static_cast<std::size_t>(from)];
                const std::array<float, 3> up = {levels[static_cast<std::size_t>(level)][r].at[0] - below.at[0], levels[static_cast<std::size_t>(level)][r].at[1] - below.at[1],
                                                 levels[static_cast<std::size_t>(level)][r].at[2] - below.at[2]};
                const float length = std::hypot(up[0], up[1], up[2]);
                const float cosine = length > 1e-6f ? std::clamp(up[1] / length, 0.2f, 1.0f) : 1.0f;
                levels[static_cast<std::size_t>(level)][r].radius *= 2.0f * cosine / (1.0f + cosine);
            }
            if (from >= 0 && children[from] == 1 && tube_of[static_cast<std::size_t>(level - 1)][static_cast<std::size_t>(from)] >= 0) {
                const int tube = tube_of[static_cast<std::size_t>(level - 1)][static_cast<std::size_t>(from)];
                out[static_cast<std::size_t>(tube)].rings.push_back(rings[r]);
                tube_of[static_cast<std::size_t>(level)][r] = tube;
                continue;
            }
            TrunkShape tube;
            tube.along_u = along_u;
            tube.shaded = !colours.empty();
            branch.push_back(from >= 0);
            begun.push_back(level);
            if (from >= 0) {
                tube.rings.push_back(levels[static_cast<std::size_t>(level - 1)][static_cast<std::size_t>(from)]);
            }
            tube.rings.push_back(rings[r]);
            tube_of[static_cast<std::size_t>(level)][r] = static_cast<int>(out.size());
            out.push_back(std::move(tube));
        }
    }
    // The trunk (a tube from its foot) stood upright under where it parts into its branches: the game's lean as its rings' middles read it,
    // a flared foot pulled one way (Matataki's), shows plainly on a round trunk (the owner's report, 2026-12-12). Each ring moved under its
    // top one, but its lowest part curving back over the game's foot at the game's girth: a foot widened round the top's place to cover the
    // game's stood well out of it, through the plants set about it (the owner's report, 2026-12-13). The cut nearest the foot lies a little
    // over it, so a ring under it stands the trunk on the ground, a little below the part's lowest corner where the ground slopes (it hovered).
    for (std::size_t t = 0; t < out.size(); t++) {
        TrunkShape &tube = out[t];
        if (branch[t] || tube.rings.size() < 2) {
            continue;
        }
        const TrunkShape::Ring &top = tube.rings.back();
        const float             foot_y = tube.rings.front().at[1];
        const float             span = std::max(top.at[1] - foot_y, 1e-3f);
        for (TrunkShape::Ring &ring : tube.rings) {
            // Eased both ends: leaving the ground straight up, and meeting the upright part without a bend.
            const float up = std::min((ring.at[1] - foot_y) / span / kFootCurve, 1.0f);
            const float stay = 1.0f - up * up * (3.0f - 2.0f * up);
            ring.at[0] = top.at[0] + (ring.at[0] - top.at[0]) * stay;
            ring.at[2] = top.at[2] + (ring.at[2] - top.at[2]) * stay;
        }
        // Only a tube from the part's foot: one starting higher (over a cut that found no ring) isn't stood on the ground.
        if (begun[t] == 0) {
            TrunkShape::Ring ground = tube.rings.front();
            ground.at[1] = low - kFootSink * ground.radius;
            tube.rings.insert(tube.rings.begin(), ground);
        }
    }
    std::erase_if(out, [](const TrunkShape &tube) { return tube.rings.size() < 2; });
    return out;
}

// A trunk rule's parts (Rule::trunk), from their triangles: those sharing a corner's place one part, each its tube (TrunkOf); the
// triangles of a part that can't be read put in left, to stay as the game drew them.
std::vector<TrunkShape> TrunkParts(const render::Draw3DVisual &visual, std::span<const std::array<std::uint32_t, 3>> corners, std::span<const std::size_t> members,
                                   std::set<std::size_t> &left) {
    std::vector<std::size_t> part(members.size());
    std::iota(part.begin(), part.end(), std::size_t{0});
    const auto root = [&](std::size_t i) {
        while (part[i] != i) {
            i = part[i] = part[part[i]];
        }
        return i;
    };
    const auto place = [&](std::uint32_t v) {
        const float *p = visual.vertices[v].position;
        return std::array<long, 3>{std::lround(p[0] * 100.0f), std::lround(p[1] * 100.0f), std::lround(p[2] * 100.0f)};
    };
    std::map<std::array<long, 3>, std::size_t> first_at;
    for (std::size_t i = 0; i < members.size(); i++) {
        for (const std::uint32_t v : corners[members[i]]) {
            const auto [found, made] = first_at.try_emplace(place(v), i);
            if (!made) {
                part[root(i)] = root(found->second);
            }
        }
    }
    struct Part {
        std::vector<std::array<float, 3>> points;
        std::vector<std::array<float, 2>> uvs;
        std::vector<std::array<float, 4>> colours;
        std::vector<std::size_t>          members;
    };
    std::map<std::size_t, Part> of_part;
    for (std::size_t i = 0; i < members.size(); i++) {
        Part &part_of = of_part[root(i)];
        part_of.members.push_back(members[i]);
        for (const std::uint32_t v : corners[members[i]]) {
            const auto &vertex = visual.vertices[v];
            part_of.points.push_back({vertex.position[0], vertex.position[1], vertex.position[2]});
            part_of.uvs.push_back({vertex.uv[0], vertex.uv[1]});
            if (visual.vertex_colour) {
                part_of.colours.push_back({static_cast<float>(vertex.color[0]) / 128.0f, static_cast<float>(vertex.color[1]) / 128.0f,
                                           static_cast<float>(vertex.color[2]) / 128.0f, static_cast<float>(vertex.color[3]) / 128.0f});
            }
        }
    }
    std::vector<TrunkShape> out;
    for (const auto &[root_of, part_of] : of_part) {
        // A trunk parting into branches (Matataki's) its trunk's and each branch's tubes, from cuts across it (TrunkBranches): its triangles
        // stay its tree's trunk for the crown's limbs, which grow from their tips.
        if (std::isfinite(ForkHeight(part_of.points))) {
            std::vector<TrunkShape> branches = TrunkBranches(part_of.points, part_of.uvs, part_of.colours);
            if (branches.empty()) {
                left.insert(part_of.members.begin(), part_of.members.end());
            }
            for (TrunkShape &branch : branches) {
                out.push_back(std::move(branch));
            }
            continue;
        }
        if (std::optional<TrunkShape> shape = TrunkOf(part_of.points, part_of.uvs, part_of.colours)) {
            out.push_back(std::move(*shape));
        } else {
            left.insert(part_of.members.begin(), part_of.members.end());
        }
    }
    return out;
}

// A rock rule's parts (Rule::rock), from their triangles: those sharing a corner's place one part (a rock of a pile).
std::vector<RockPart> RockParts(const render::Draw3DVisual &visual, std::span<const std::array<std::uint32_t, 3>> corners, std::span<const std::size_t> members) {
    std::vector<std::size_t> part(members.size());
    std::iota(part.begin(), part.end(), std::size_t{0});
    const auto root = [&](std::size_t i) {
        while (part[i] != i) {
            i = part[i] = part[part[i]];
        }
        return i;
    };
    const auto place = [&](std::uint32_t v) {
        const float *p = visual.vertices[v].position;
        return std::array<long, 3>{std::lround(p[0] * 100.0f), std::lround(p[1] * 100.0f), std::lround(p[2] * 100.0f)};
    };
    std::map<std::array<long, 3>, std::size_t> first_at;
    for (std::size_t i = 0; i < members.size(); i++) {
        for (const std::uint32_t v : corners[members[i]]) {
            const auto [found, made] = first_at.try_emplace(place(v), i);
            if (!made) {
                part[root(i)] = root(found->second);
            }
        }
    }
    std::map<std::size_t, RockPart> of_part;
    for (std::size_t i = 0; i < members.size(); i++) {
        RockPart &rock = of_part[root(i)];
        for (const std::uint32_t v : corners[members[i]]) {
            const auto &vertex = visual.vertices[v];
            rock.positions.push_back({vertex.position[0], vertex.position[1], vertex.position[2]});
            rock.normals.push_back({vertex.normal[0], vertex.normal[1], vertex.normal[2]});
            rock.uvs.push_back({vertex.uv[0], vertex.uv[1]});
            if (visual.vertex_colour) {
                rock.colours.push_back({static_cast<float>(vertex.color[0]) / 128.0f, static_cast<float>(vertex.color[1]) / 128.0f,
                                        static_cast<float>(vertex.color[2]) / 128.0f, static_cast<float>(vertex.color[3]) / 128.0f});
            }
        }
    }
    std::vector<RockPart> out;
    for (auto &[root_of, rock] : of_part) {
        out.push_back(std::move(rock));
    }
    return out;
}

// A plant whose cards all lie in one upright plane (a tuft of one card): its spread along the ground in that plane, so a round plant stands as wide as the card whichever way the card faces (Fit takes only the box,
// which a card turned 45 degrees shrinks and one along an axis flattens). 0 for crossed or spread cards, or a plane lying down.
float FlatWidth(const render::Draw3DVisual &visual, std::span<const std::array<std::uint32_t, 3>> corners, std::span<const std::size_t> members,
                const Tree &tree) {
    std::optional<std::array<float, 3>> plane;
    std::array<float, 3>                on{};
    const float                         tall = std::max(tree.high[1] - tree.low[1], 1e-3f);
    for (const std::size_t c : members) {
        const float *a = visual.vertices[corners[c][0]].position;
        const float *b = visual.vertices[corners[c][1]].position;
        const float *d = visual.vertices[corners[c][2]].position;
        const std::array<float, 3> n = Cross({b[0] - a[0], b[1] - a[1], b[2] - a[2]}, {d[0] - a[0], d[1] - a[1], d[2] - a[2]});
        const float                l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (!(l > 1e-6f)) {
            continue;
        }
        const std::array<float, 3> unit = {n[0] / l, n[1] / l, n[2] / l};
        if (!plane) {
            if (std::abs(unit[1]) > 0.3f) {
                return 0.0f; // not upright
            }
            plane = unit;
            on = {a[0], a[1], a[2]};
        } else if (std::abs(unit[0] * (*plane)[0] + unit[1] * (*plane)[1] + unit[2] * (*plane)[2]) < 0.98f) {
            return 0.0f; // turned another way: crossed cards
        }
        for (const float *p : {a, b, d}) {
            const float off = (p[0] - on[0]) * (*plane)[0] + (p[1] - on[1]) * (*plane)[1] + (p[2] - on[2]) * (*plane)[2];
            if (std::abs(off) > 0.05f * tall) {
                return 0.0f; // parallel but apart
            }
        }
    }
    if (!plane) {
        return 0.0f;
    }
    // Along the ground in its plane (its normal across the up), a lean of the card adding nothing.
    const float gx = -(*plane)[2];
    const float gz = (*plane)[0];
    const float gl = std::hypot(gx, gz);
    float       least = std::numeric_limits<float>::max();
    float       most = std::numeric_limits<float>::lowest();
    for (const std::size_t c : members) {
        for (const std::uint32_t v : corners[c]) {
            const float *p = visual.vertices[v].position;
            const float  along = (p[0] * gx + p[2] * gz) / gl;
            least = std::min(least, along);
            most = std::max(most, along);
        }
    }
    return most - least;
}

std::vector<Tree> SplitCards(render::Draw3DVisual &visual, std::span<const Rule> rules, const std::function<std::string(int)> &picture_of) {
    if (rules.empty() || visual.immediate || visual.strips.empty() || visual.indices.empty()) {
        return {};
    }
    // The rules of each strip's picture (one picture may hold several crowns), by its texture.
    std::vector<std::vector<int>>      rules_of(visual.strips.size());
    std::map<int, std::vector<int>>    by_texture;
    bool                               any = false;
    for (std::size_t s = 0; s < visual.strips.size(); s++) {
        const render::Draw3DStrip &strip = visual.strips[s];
        if (strip.texture < 0 || strip.own_texture) {
            continue;
        }
        auto found = by_texture.find(strip.texture);
        if (found == by_texture.end()) {
            const std::string picture = picture_of(strip.texture);
            std::vector<int>  of;
            for (std::size_t r = 0; r < rules.size(); r++) {
                if (rules[r].picture == picture) {
                    of.push_back(static_cast<int>(r));
                }
            }
            found = by_texture.emplace(strip.texture, std::move(of)).first;
        }
        rules_of[s] = found->second;
        any = any || !found->second.empty();
    }
    if (!any) {
        return {};
    }
    // Each triangle a card (of the rule whose region holds every corner) or not, and each card's box.
    std::vector<std::vector<int>> card_of(visual.strips.size()); // per strip, per triangle: its index among the cards, or -1
    std::vector<Box>              cards;
    std::vector<int>              card_rule;
    std::vector<std::array<std::uint32_t, 3>> card_corners; // its vertices
    for (std::size_t s = 0; s < visual.strips.size(); s++) {
        const render::Draw3DStrip &strip = visual.strips[s];
        for (std::uint32_t i = strip.first_index; i + 2 < strip.first_index + strip.index_count; i += 3) {
            const std::uint32_t corner[3] = {visual.indices[i], visual.indices[i + 1], visual.indices[i + 2]};
            int                 rule = -1;
            for (const int r : rules_of[s]) {
                if (std::ranges::all_of(corner, [&](std::uint32_t v) {
                        return v < visual.vertices.size() && Within(visual.vertices[v].uv, rules[static_cast<std::size_t>(r)].region);
                    })) {
                    rule = r;
                    break;
                }
            }
            if (rule < 0) {
                card_of[s].push_back(-1);
                continue;
            }
            Box box;
            for (const std::uint32_t v : corner) {
                box.Add(visual.vertices[v].position);
            }
            card_of[s].push_back(static_cast<int>(cards.size()));
            cards.push_back(box);
            card_rule.push_back(rule);
            card_corners.push_back({corner[0], corner[1], corner[2]});
        }
    }
    if (cards.empty()) {
        return {};
    }
    // Trees: cards whose boxes overlap, gathered until none more join, whichever crowns they show (a tree's crown on top and another's
    // under it, as Norune's), each tree the crown of the most of its cards.
    std::vector<int> tree_of(cards.size());
    std::iota(tree_of.begin(), tree_of.end(), 0);
    const auto root = [&](int c) {
        while (tree_of[static_cast<std::size_t>(c)] != c) {
            c = tree_of[static_cast<std::size_t>(c)] = tree_of[static_cast<std::size_t>(tree_of[static_cast<std::size_t>(c)])];
        }
        return c;
    };
    // An each_card rule's cards are one group, apart from every other rule's: each is laid along by itself, all drawn together.
    const auto each = [&](std::size_t c) {
        const Rule &rule = rules[static_cast<std::size_t>(card_rule[c])];
        return rule.each_card || rule.poles || rule.trunk || rule.rock || rule.bark || rule.mat || rule.fringe;
    };
    std::map<int, int> first_of_rule;
    for (std::size_t c = 0; c < cards.size(); c++) {
        if (each(c)) {
            const auto [found, made] = first_of_rule.try_emplace(card_rule[c], static_cast<int>(c));
            if (!made) {
                tree_of[static_cast<std::size_t>(root(static_cast<int>(c)))] = root(found->second);
            }
        }
    }
    // A by_corners rule's cards (a palm's crown) are a plant where they share a corner's place, whatever else their boxes overlap: Muska
    // Lacka's palms stand close enough that their fronds reach into each other's, and as one plant two crowns were fitted as one, on one
    // trunk. An only_joining rule's card over such plants (a curling frond under a palm's crown) joins the one whose middle is nearest.
    const auto by_corners = [&](std::size_t c) { return rules[static_cast<std::size_t>(card_rule[c])].by_corners; };
    std::vector<bool> joined(cards.size());
    {
        std::map<std::array<long, 3>, int> first_at;
        for (std::size_t c = 0; c < cards.size(); c++) {
            if (!by_corners(c)) {
                continue;
            }
            for (const std::uint32_t v : card_corners[c]) {
                const float *p = visual.vertices[v].position;
                const auto [found, made] = first_at.try_emplace(PlaceKey({p[0], p[1], p[2]}), static_cast<int>(c));
                if (!made) {
                    tree_of[static_cast<std::size_t>(root(static_cast<int>(c)))] = root(found->second);
                }
            }
        }
        std::map<int, Box> crowns;
        for (std::size_t c = 0; c < cards.size(); c++) {
            if (by_corners(c)) {
                crowns[root(static_cast<int>(c))].Merge(cards[c]);
            }
        }
        const auto middle = [](const Box &box, int a) { return 0.5f * (box.low[static_cast<std::size_t>(a)] + box.high[static_cast<std::size_t>(a)]); };
        for (std::size_t c = 0; c < cards.size() && !crowns.empty(); c++) {
            if (!rules[static_cast<std::size_t>(card_rule[c])].only_joining) {
                continue;
            }
            int   nearest = -1;
            float best = std::numeric_limits<float>::max();
            for (const auto &[crown, box] : crowns) {
                const float d = std::hypot(middle(box, 0) - middle(cards[c], 0), middle(box, 2) - middle(cards[c], 2));
                if (box.Overlaps(cards[c]) && d < best) {
                    best = d;
                    nearest = crown;
                }
            }
            if (nearest >= 0) {
                tree_of[static_cast<std::size_t>(root(static_cast<int>(c)))] = root(nearest);
                joined[c] = true;
            }
        }
    }
    // An overgrown rule's cards (a sign) group only with their own rule's, never with a plant's in front of them.
    const auto overgrown = [&](std::size_t c) { return rules[static_cast<std::size_t>(card_rule[c])].overgrown ? card_rule[c] : -1; };
    const auto apart = [&](std::size_t c) { return each(c) || by_corners(c) || joined[c]; };
    for (std::size_t a = 0; a < cards.size(); a++) {
        if (apart(a)) {
            continue;
        }
        for (std::size_t b = a + 1; b < cards.size(); b++) {
            if (!apart(b) && overgrown(a) == overgrown(b) && cards[a].Overlaps(cards[b])) {
                tree_of[static_cast<std::size_t>(root(static_cast<int>(a)))] = root(static_cast<int>(b));
            }
        }
    }
    std::vector<int> group(cards.size());
    for (std::size_t c = 0; c < cards.size(); c++) {
        group[c] = root(static_cast<int>(c));
    }
    std::vector<bool> keep(cards.size());
    for (std::size_t c = 0; c < cards.size(); c++) {
        keep[c] = each(c) || overgrown(c) >= 0 || by_corners(c) || joined[c]; // a sign whole: cut into cells, no piece would span its region (OvergrownMoss); a palm's crown one already
    }
    Regroup(cards, group, keep);
    std::map<int, Tree>               trees;
    std::map<int, std::map<int, int>> votes; // each tree's cards by their crown
    std::map<int, std::vector<std::size_t>> members_of;
    for (std::size_t c = 0; c < cards.size(); c++) {
        Tree &tree = trees[group[c]];
        members_of[group[c]].push_back(c);
        votes[group[c]][card_rule[c]]++;
        if (tree.rule < 0) {
            tree.low = cards[c].low;
            tree.high = cards[c].high;
            tree.rule = card_rule[c];
        }
        for (int a = 0; a < 3; a++) {
            tree.low[a] = std::min(tree.low[a], cards[c].low[a]);
            tree.high[a] = std::max(tree.high[a], cards[c].high[a]);
        }
    }
    // A flat lie of cards (a star laid on the ground, a plant's picture seen from above) isn't a plant to stand up, nor are cards only of rules
    // taken where they join another's: left as the game's.
    std::set<int> flat;
    for (const auto &[r, tree] : trees) {
        const float wide = std::max(tree.high[0] - tree.low[0], tree.high[2] - tree.low[2]);
        const bool  joined = std::ranges::any_of(votes[r], [&](const auto &vote) { return !rules[static_cast<std::size_t>(vote.first)].only_joining; });
        const Rule &rule = rules[static_cast<std::size_t>(tree.rule)];
        if (!rule.each_card && !rule.poles && !rule.trunk && !rule.rock && !rule.bark && !rule.overgrown && !rule.mat && !rule.fringe &&
            (tree.high[1] - tree.low[1] < kFlatShare * wide || !joined)) {
            flat.insert(r);
        }
    }
    // The plants, numbered as returned: each one's cards a part of the stand-in (stood_in_part).
    std::map<int, int> part_of;
    for (const auto &[r, tree] : trees) {
        if (!flat.contains(r)) {
            const int part = static_cast<int>(part_of.size());
            part_of[r] = part;
        }
    }
    // The rule of each plant: of the most of its cards, of those that stand alone (a joining rule's cards are another's plant's).
    std::map<int, int> best_of;
    for (const auto &[r, tree] : trees) {
        int best = -1;
        for (const auto &[rule, count] : votes[r]) {
            if (!rules[static_cast<std::size_t>(rule)].only_joining && (best < 0 || count > votes[r][best])) {
                best = rule;
            }
        }
        best_of[r] = best;
    }
    // A trunk rule's plants' tubes, found before the strips are split, so a part that can't be read (left) stays with the game's.
    std::map<int, std::vector<TrunkShape>> trunks_of;
    std::set<std::size_t>                  left;
    for (const auto &[r, tree] : trees) {
        if (!flat.contains(r) && best_of[r] >= 0 && rules[static_cast<std::size_t>(best_of[r])].trunk) {
            trunks_of[r] = TrunkParts(visual, card_corners, members_of[r], left);
        }
    }
    // Each strip's triangles split: the rest where they were, each plant's cards after them in a strip of their own, stood in.
    std::vector<std::uint32_t>       indices;
    std::vector<render::Draw3DStrip> strips;
    std::vector<std::int32_t>        materials;
    indices.reserve(visual.indices.size());
    for (std::size_t s = 0; s < visual.strips.size(); s++) {
        const render::Draw3DStrip &strip = visual.strips[s];
        const std::int32_t         material = s < visual.mdt_materials.size() ? visual.mdt_materials[s] : -1;
        std::map<int, std::vector<std::uint32_t>> crowns; // by part
        render::Draw3DStrip                       kept = strip;
        kept.first_index = static_cast<std::uint32_t>(indices.size());
        std::size_t t = 0;
        for (std::uint32_t i = strip.first_index; i + 2 < strip.first_index + strip.index_count; i += 3, t++) {
            const std::uint32_t corner[3] = {visual.indices[i], visual.indices[i + 1], visual.indices[i + 2]};
            const int           card = card_of[s][t];
            if (card >= 0 && !flat.contains(group[static_cast<std::size_t>(card)]) && !left.contains(static_cast<std::size_t>(card))) {
                std::vector<std::uint32_t> &crown = crowns[part_of.at(group[static_cast<std::size_t>(card)])];
                crown.insert(crown.end(), corner, corner + 3);
            } else {
                indices.insert(indices.end(), corner, corner + 3);
            }
        }
        kept.index_count = static_cast<std::uint32_t>(indices.size()) - kept.first_index;
        if (kept.index_count > 0 || crowns.empty()) {
            strips.push_back(kept);
            materials.push_back(material);
        }
        for (const auto &[part, crown] : crowns) {
            render::Draw3DStrip cut = strip;
            cut.first_index = static_cast<std::uint32_t>(indices.size());
            cut.index_count = static_cast<std::uint32_t>(crown.size());
            cut.stood_in = true;
            cut.stood_in_part = part;
            indices.insert(indices.end(), crown.begin(), crown.end());
            strips.push_back(cut);
            materials.push_back(material);
        }
    }
    if (flat.size() == trees.size()) {
        return {}; // nothing but flat lies: the visual as it was
    }
    visual.indices = std::move(indices);
    visual.strips = std::move(strips);
    if (!visual.mdt_materials.empty()) {
        visual.mdt_materials = std::move(materials);
    }
    std::vector<Tree> found;
    for (auto &[r, tree] : trees) {
        if (flat.contains(r)) {
            continue;
        }
        const int best = best_of[r];
        tree.rule = best;
        if (best >= 0 && rules[static_cast<std::size_t>(best)].rock) {
            tree.rocks = RockParts(visual, card_corners, members_of[r]);
        } else if (best >= 0 && rules[static_cast<std::size_t>(best)].bark) {
            tree.barks = RockParts(visual, card_corners, members_of[r]);
        } else if (best >= 0 && (rules[static_cast<std::size_t>(best)].overgrown || rules[static_cast<std::size_t>(best)].mat ||
                                 rules[static_cast<std::size_t>(best)].fringe)) {
            tree.overgrown = RockParts(visual, card_corners, members_of[r]);
        } else if (best >= 0 && rules[static_cast<std::size_t>(best)].trunk) {
            tree.trunks = std::move(trunks_of[r]);
        } else if (best >= 0 && rules[static_cast<std::size_t>(best)].poles) {
            tree.poles = PoleParts(visual, card_corners, members_of[r]);
        } else if (best >= 0 && rules[static_cast<std::size_t>(best)].each_card) {
            tree.cards = CardFrames(visual, card_corners, members_of[r]);
        } else {
            tree.flat_width = FlatWidth(visual, card_corners, members_of[r], tree);
        }
        found.push_back(tree);
    }
    return found;
}

void Find(render::Draw3DVisual &visual) {
    const std::scoped_lock guard(g_lock);
    if (g_rules.empty() || visual.immediate || visual.strips.empty() || visual.indices.empty()) {
        return;
    }
    // The rules of the pictures this visual shows, their models read (once, at the first piece showing one): where one can't be, its crowns
    // stay the game's.
    std::map<int, std::string> pictures;
    for (const render::Draw3DStrip &strip : visual.strips) {
        if (strip.texture >= 0 && !strip.own_texture && !pictures.contains(strip.texture)) {
            pictures.emplace(strip.texture, render::PortTexturePicture(strip.texture));
        }
    }
    std::vector<Rule> usable;
    for (const Rule &rule : g_rules) {
        if (std::ranges::any_of(pictures, [&](const auto &shown) { return shown.second == rule.picture; }) && MadeFor(rule.model)) {
            usable.push_back(rule);
        }
    }
    const std::vector<Tree> trees = usable.empty() ? std::vector<Tree>{} : SplitCards(visual, usable, [&](int texture) { return pictures.at(texture); });
    // Its textured triangles that aren't cards, of any picture (a palm's trunk has its own): a tree's trunk and branches, joined to its crown
    // once the model is built, while one is (BeginModel).
    // A trunk rule's parts, stood in by their tubes (or left the game's where none was made), are still their trees' trunks.
    std::set<std::int32_t> trunk_parts;
    for (std::size_t t = 0; t < trees.size(); t++) {
        if (usable[static_cast<std::size_t>(trees[t].rule)].trunk) {
            trunk_parts.insert(static_cast<std::int32_t>(t));
        }
    }
    Trunk trunk;
    for (const render::Draw3DStrip &strip : visual.strips) {
        if (!g_loading || (strip.stood_in && !trunk_parts.contains(strip.stood_in_part)) || strip.texture < 0 || strip.own_texture) {
            continue;
        }
        for (std::uint32_t i = strip.first_index; i + 2 < strip.first_index + strip.index_count; i += 3) {
            Triangle             triangle{};
            std::array<float, 3> vs{};
            std::array<float, 4> colour{};
            std::array<float, 4> uv = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::lowest(),
                                       std::numeric_limits<float>::lowest()};
            for (int c = 0; c < 3; c++) {
                const auto &vertex = visual.vertices[visual.indices[i + static_cast<std::uint32_t>(c)]];
                triangle[static_cast<std::size_t>(c)] = {vertex.position[0], vertex.position[1], vertex.position[2]};
                uv = {std::min(uv[0], vertex.uv[0]), std::min(uv[1], vertex.uv[1]), std::max(uv[2], vertex.uv[0]), std::max(uv[3], vertex.uv[1])};
                vs[static_cast<std::size_t>(c)] = vertex.uv[1];
                for (std::size_t k = 0; k < 4; k++) {
                    colour[k] += (visual.vertex_colour ? static_cast<float>(vertex.color[k]) : 128.0f) / (3.0f * 128.0f);
                }
            }
            trunk.triangles.push_back(triangle);
            trunk.uvs.push_back(uv);
            trunk.vs.push_back(vs);
            trunk.colours.push_back(colour);
            // A trunk rule's parts are drawn in their model's bark, not the game's: the crown's limbs keep their own (no bark of the trunk's).
            trunk.textures.push_back(strip.stood_in ? std::string() : strip.texture_name);
        }
    }
    if (!trunk.triangles.empty() && g_loading) {
        g_trunks[&visual] = std::move(trunk);
    }
    if (trees.empty()) {
        return;
    }
    auto crowns = std::make_shared<Crowns>();
    for (std::size_t t = 0; t < trees.size(); t++) {
        const Tree &tree = trees[t];
        const Rule &rule = usable[static_cast<std::size_t>(tree.rule)];
        if (rule.trunk || rule.poles || rule.rock || rule.bark || rule.overgrown || rule.mat || rule.fringe) {
            Matrix identity{};
            identity[0] = identity[5] = identity[10] = identity[15] = 1.0f;
            crowns->trees.push_back({.made = MadeFor(rule.model),
                                     .fit = identity,
                                     .far_fit = identity,
                                     .middle = {0.5f * (tree.low[0] + tree.high[0]), 0.5f * (tree.low[1] + tree.high[1]), 0.5f * (tree.low[2] + tree.high[2])},
                                     .width = std::max(tree.high[0] - tree.low[0], tree.high[2] - tree.low[2]),
                                     .low = tree.low,
                                     .high = tree.high,
                                     .part = static_cast<std::int32_t>(t),
                                     .strands = rule.rock        ? Rocks(*MadeFor(rule.model), tree.rocks)
                                                : rule.overgrown ? Overgrown(*MadeFor(rule.model), tree.overgrown, rule.region)
                                                : rule.mat       ? Mats(*MadeFor(rule.model), tree.overgrown, false)
                                                : rule.fringe    ? Fringes(*MadeFor(rule.model), tree.overgrown)
                                                : rule.bark      ? Barks(*MadeFor(rule.model), tree.barks, rule.moss)
                                                : rule.trunk ? Trunks(*MadeFor(rule.model), tree.trunks, rule.region)
                                                             : Poles(*MadeFor(rule.model), tree.poles)});
            crowns->trees.back().strand = true;
            crowns->trees.back().keeps = rule.overgrown || rule.fringe;
            crowns->trees.back().shown = !crowns->trees.back().strands.empty(); // none made: the game's parts stay
            if (Tracing()) {
                std::println(stderr, "crowns: {} {} of {} ({:.2f} {:.2f} {:.2f} {:.2f})",
                             rule.rock ? tree.rocks.size() : rule.bark ? tree.barks.size() : (rule.overgrown || rule.mat || rule.fringe) ? tree.overgrown.size() : rule.trunk ? tree.trunks.size() : tree.poles.size(),
                             rule.rock ? "rocks" : rule.bark ? "barks" : rule.overgrown ? "overgrown parts" : rule.mat ? "mats" : rule.fringe ? "fringes" : rule.trunk ? "trunks" : "poles", rule.picture, rule.region[0],
                             rule.region[1], rule.region[2], rule.region[3]);
                for (const TrunkShape &shape : tree.trunks) {
                    std::println(stderr, "crowns:   a trunk of {} rings, {} along, {}, its foot's radius {:.2f} colour {:.2f}", shape.rings.size(),
                                 shape.along_u ? "u" : "v", shape.shaded ? "shaded" : "lit", shape.rings.front().radius,
                                 shape.rings.front().colour[0]);
                }
            }
            continue;
        }
        if (!tree.cards.empty()) {
            Matrix identity{};
            identity[0] = identity[5] = identity[10] = identity[15] = 1.0f;
            crowns->trees.push_back({.made = MadeFor(rule.model),
                                     .fit = identity,
                                     .far_fit = identity,
                                     .middle = {0.5f * (tree.low[0] + tree.high[0]), 0.5f * (tree.low[1] + tree.high[1]), 0.5f * (tree.low[2] + tree.high[2])},
                                     .width = std::max(tree.high[0] - tree.low[0], tree.high[2] - tree.low[2]),
                                     .low = tree.low,
                                     .high = tree.high,
                                     .part = static_cast<std::int32_t>(t),
                                     .strands = MadeFor(rule.model)->rails.empty() && MadeFor(rule.model)->posts.empty() && !MadeFor(rule.model)->sag
                                                    ? Strands(*MadeFor(rule.model), tree.cards)
                                                    : Poles(*MadeFor(rule.model), CardPoles(MadeFor(rule.model)->rails, MadeFor(rule.model)->posts, tree.cards,
                                                                                           MadeFor(rule.model)->sag)),
                                     .strand_flutter = StrandFlutter(*MadeFor(rule.model), tree.cards)});
            crowns->trees.back().strand = true;
            crowns->trees.back().shown = !crowns->trees.back().strands.empty(); // none made: the game's cards stay
            if (Tracing()) {
                std::println(stderr, "crowns: {} strand cards of {} ({:.2f} {:.2f} {:.2f} {:.2f})", tree.cards.size(), rule.picture, rule.region[0],
                             rule.region[1], rule.region[2], rule.region[3]);
            }
            continue;
        }
        // A round plant (strips radiating from its heart, or a whole tree the game draws on a billboard, "round") on one card stands as wide
        // as the card both ways across, whichever way it faces.
        Box whole{tree.low, tree.high};
        if (tree.flat_width > 0.0f && (MadeFor(rule.model)->leaves || MadeFor(rule.model)->round)) {
            const float half = 0.5f * tree.flat_width;
            const float mx = 0.5f * (tree.low[0] + tree.high[0]);
            const float mz = 0.5f * (tree.low[2] + tree.high[2]);
            whole = Box{{mx - half, tree.low[1], mz - half}, {mx + half, tree.high[1], mz + half}};
        }
        for (const Box &box : Segments(whole)) {
            crowns->trees.push_back({.made = MadeFor(rule.model),
                                     .fit = Fit(MadeFor(rule.model)->low, MadeFor(rule.model)->high, box),
                                     .far_fit = Fit(MadeFor(rule.model)->far_low, MadeFor(rule.model)->far_high, box),
                                     .middle = {0.5f * (box.low[0] + box.high[0]), 0.5f * (box.low[1] + box.high[1]), 0.5f * (box.low[2] + box.high[2])},
                                     .width = std::max(box.high[0] - box.low[0], box.high[2] - box.low[2]),
                                     .low = box.low,
                                     .high = box.high,
                                     .part = static_cast<std::int32_t>(t),
                                     .sway_from = box.low[1]});
            if (Tracing()) {
                std::println(stderr, "crowns: a tree of {} ({:.2f} {:.2f} {:.2f} {:.2f}) at ({:.1f} {:.1f} {:.1f}) to ({:.1f} {:.1f} {:.1f})", rule.picture,
                             rule.region[0], rule.region[1], rule.region[2], rule.region[3], box.low[0], box.low[1], box.low[2], box.high[0], box.high[1],
                             box.high[2]);
            }
        }
    }
    if (g_loading) {
        g_waiting[&visual] = crowns;
    }
    visual.stand_in = std::move(crowns);
}

void BeginModel() {
    const std::scoped_lock guard(g_lock);
    g_trunks.clear();
    g_waiting.clear();
    g_loading = true;
}

void Connect(std::span<const Framed> frames) {
    const std::scoped_lock guard(g_lock);
    if (!g_waiting.empty()) {
        // Every frame's trunk pieces, placed in the model at rest.
        struct Piece {
            std::vector<Triangle> triangles;
            Matrix                world;
            std::array<float, 4>  uv{};    // its uvs' box
            std::string           texture; // its most triangles'
            std::array<float, 4>  colour{}; // its corners' mean colour
            std::vector<std::array<float, 3>> vs; // each triangle's corners' v
            Box                   bounds;   // in its own frame
        };
        std::vector<Piece> pieces;
        for (const Framed &frame : frames) {
            const render::Draw3DVisual *visual = render::Draw3DFindVisual(frame.block);
            if (const auto found = g_trunks.find(visual); visual != nullptr && found != g_trunks.end()) {
                const Trunk &trunk = found->second;
                for (const std::vector<std::size_t> &indices : Pieces(trunk.triangles)) {
                    Piece                      piece{.world = frame.world};
                    std::map<std::string, int> by_texture;
                    piece.uv = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::lowest(),
                                std::numeric_limits<float>::lowest()};
                    for (const std::size_t t : indices) {
                        piece.triangles.push_back(trunk.triangles[t]);
                        for (const auto &corner : trunk.triangles[t]) {
                            piece.bounds.Add(corner.data());
                        }
                        piece.vs.push_back(trunk.vs[t]);
                        for (std::size_t k = 0; k < 4; k++) {
                            piece.colour[k] += trunk.colours[t][k] / static_cast<float>(indices.size());
                        }
                        piece.uv = {std::min(piece.uv[0], trunk.uvs[t][0]), std::min(piece.uv[1], trunk.uvs[t][1]), std::max(piece.uv[2], trunk.uvs[t][2]),
                                    std::max(piece.uv[3], trunk.uvs[t][3])};
                        by_texture[trunk.textures[t]]++;
                    }
                    piece.texture = std::ranges::max_element(by_texture, {}, [](const auto &entry) { return entry.second; })->first;
                    pieces.push_back(std::move(piece));
                }
            }
        }
        for (const Framed &frame : frames) {
            const render::Draw3DVisual *visual = render::Draw3DFindVisual(frame.block);
            const auto                  waiting = g_waiting.find(visual);
            if (visual == nullptr || waiting == g_waiting.end()) {
                continue;
            }
            const std::optional<Matrix> back = data::pack_models::Inverse(frame.world);
            if (!back) {
                continue;
            }
            // Each piece of trunk the tree's whose box its top stands in, nearest the box's middle: in the crown's frame's space.
            std::vector<std::vector<Triangle>> trunk_of(waiting->second->trees.size());
            std::vector<Bark>                  bark_of(waiting->second->trees.size()); // the tree's largest piece's bark, its limbs' too
            std::vector<std::size_t>           largest(waiting->second->trees.size(), 0);
            std::vector<std::vector<Triangle>> main_piece(waiting->second->trees.size()); // its trunk: a trunk rule's part, else its largest piece
            std::vector<std::pair<bool, std::size_t>> main_rank(waiting->second->trees.size(), {false, 0});
            // The crowns' boxes together, reaching twice their height below (where trunks stand) and a tenth of their width aside, for a quick
            // test before a piece is placed: it holds every piece the test below can take.
            Box near;
            for (const Placed &tree : waiting->second->trees) {
                if (tree.strand) {
                    continue; // strands grow from no trunk
                }
                const float tall = tree.high[1] - tree.low[1];
                const float margin = 0.1f * tree.width;
                near.Merge(Box{{tree.low[0] - margin, tree.low[1] - 2.0f * tall, tree.low[2] - margin}, {tree.high[0] + margin, tree.high[1], tree.high[2] + margin}});
            }
            for (const Piece &piece : pieces) {
                const Matrix          to_crown = data::pack_models::Multiply(*back, piece.world);
                if (!near.Overlaps(PlacedBounds(piece.bounds, to_crown))) {
                    continue;
                }
                std::vector<Triangle> placed;
                std::array<float, 3>  top{0.0f, std::numeric_limits<float>::lowest(), 0.0f};
                float                 bottom = std::numeric_limits<float>::max();
                for (const Triangle &triangle : piece.triangles) {
                    Triangle moved{};
                    for (std::size_t c = 0; c < 3; c++) {
                        moved[c] = Apply(to_crown, triangle[c]);
                        if (moved[c][1] > top[1]) {
                            top = moved[c];
                        }
                        bottom = std::min(bottom, moved[c][1]);
                    }
                    placed.push_back(moved);
                }
                Box spread;
                for (const Triangle &triangle : placed) {
                    for (const auto &corner : triangle) {
                        spread.Add(corner.data());
                    }
                }
                const std::array<float, 2> across = {spread.high[0] - spread.low[0], spread.high[2] - spread.low[2]};
                int   owner = -1;
                float nearest = std::numeric_limits<float>::max();
                for (std::size_t t = 0; t < waiting->second->trees.size(); t++) {
                    const Placed &tree = waiting->second->trees[t];
                    if (tree.strand) {
                        continue;
                    }
                    const float   margin = 0.1f * tree.width;
                    // A trunk rises into its crown from well below it (a post beside a shrub on the ground doesn't).
                    const float tall = tree.high[1] - tree.low[1];
                    if (top[0] < tree.low[0] - margin || top[0] > tree.high[0] + margin || top[2] < tree.low[2] - margin || top[2] > tree.high[2] + margin ||
                        top[1] > tree.high[1] || top[1] < tree.low[1] - 0.5f * tall || bottom > tree.low[1] - kTrunkBelow * tall ||
                        std::max(across[0], across[1]) > kTrunkWidest * tree.width) {
                        continue; // and a trunk is narrower than its crown (a wall, a roof isn't)
                    }
                    const float d = std::hypot(top[0] - tree.middle[0], top[2] - tree.middle[2]);
                    if (d < nearest) {
                        nearest = d;
                        owner = static_cast<int>(t);
                    }
                }
                if (owner >= 0) {
                    const auto o = static_cast<std::size_t>(owner);
                    // A trunk rule's part (drawn in its model's bark, so no picture of the game's: piece.texture empty) is the trunk a palm's
                    // crown sits on before any larger piece (a cluster of dates under the crown as large as Muska Lacka's trunks).
                    if (const std::pair<bool, std::size_t> rank = {piece.texture.empty(), placed.size()}; rank > main_rank[o]) {
                        main_rank[o] = rank;
                        main_piece[o] = placed;
                    }
                    if (placed.size() > largest[o] && !piece.texture.empty()) {
                        float low = std::numeric_limits<float>::max();
                        for (const Triangle &triangle : placed) {
                            for (const auto &corner : triangle) {
                                low = std::min(low, corner[1]);
                            }
                        }
                        largest[o] = placed.size();
                        // Which way its bark runs up it: v against height over its corners.
                        float lean = 0.0f;
                        for (std::size_t t = 0; t < placed.size(); t++) {
                            for (std::size_t c = 0; c < 3; c++) {
                                lean += (placed[t][c][1] - 0.5f * (top[1] + low)) * (piece.vs[t][c] - 0.5f * (piece.uv[1] + piece.uv[3]));
                            }
                        }
                        // Inside its box by a little, so filtering never reaches the atlas's texels beside it.
                        const float inset_u = 0.02f * (piece.uv[2] - piece.uv[0]);
                        const float inset_v = 0.02f * (piece.uv[3] - piece.uv[1]);
                        bark_of[o] = {.texture = piece.texture,
                                      .uv = {piece.uv[0] + inset_u, piece.uv[1] + inset_v, piece.uv[2] - inset_u, piece.uv[3] - inset_v},
                                      .v_per_unit = top[1] - low > 1e-4f ? (piece.uv[3] - piece.uv[1]) / (top[1] - low) : 0.0f,
                                      .v_up = lean > 0.0f,
                                      .colour = piece.colour};
                    }
                    trunk_of[static_cast<std::size_t>(owner)].insert(trunk_of[static_cast<std::size_t>(owner)].end(), placed.begin(), placed.end());
                }
            }
            for (std::size_t t = 0; t < waiting->second->trees.size(); t++) {
                Placed &tree = waiting->second->trees[t];
                if (tree.strand) {
                    continue;
                }
                const std::vector<Tip> tips = Tips(trunk_of[t]);
                if (tips.empty() && Tracing()) {
                    std::println(stderr, "crowns: a tree with no trunk's tips found ({} triangles of trunk); {}", trunk_of[t].size(),
                                 tree.made->hub ? "a hub's crown with no trunk: the game's cards" : "its model's own limbs");
                }
                if (tips.empty()) {
                    // A crown that grows from its trunk's top (a palm's) with no trunk under it isn't one (the same picture's ground plants).
                    tree.shown = !tree.made->hub;
                    continue;
                }
                // A crown that grows from a hub (a palm's fronds) set with it on its trunk's top: the highest tip of its trunk (main_piece: a
                // trunk rule's part, else its largest piece, not a cluster of fruit in its crown), each level moved so.
                if (tree.made->hub) {
                    const std::vector<Tip> trunk_tips = Tips(main_piece[t]);
                    if (!trunk_tips.empty()) {
                        const Tip &top = std::ranges::max(trunk_tips, {}, [](const Tip &tip) { return tip.at[1]; });
                        for (Matrix *fit : {&tree.fit, &tree.far_fit}) {
                            const std::array<float, 3> hub = Apply(*fit, *tree.made->hub);
                            (*fit)[12] += top.at[0] - hub[0];
                            (*fit)[13] += top.at[1] - hub[1];
                            (*fit)[14] += top.at[2] - hub[2];
                        }
                        tree.sway_from = top.at[1]; // swaying from its hub, held on its trunk, its fronds' tips the most
                        if (Tracing()) {
                            std::println(stderr, "crowns: a crown's hub set on its trunk's top at ({:.1f} {:.1f} {:.1f})", top.at[0], top.at[1], top.at[2]);
                        }
                    }
                    continue;
                }
                if (!tree.made->limb_material || tree.made->lobes.empty()) {
                    continue;
                }
                // For each level, into its lobes as that level is fitted.
                const auto grow = [&](const Matrix &fit, int sides, int steps) {
                    std::vector<std::array<float, 4>> lobes;
                    for (const auto &lobe : tree.made->lobes) {
                        const std::array<float, 3> at = Apply(fit, {lobe[0], lobe[1], lobe[2]});
                        lobes.push_back({at[0], at[1], at[2], lobe[3]});
                    }
                    // In the game's own bark, the trunk's, so a pack replacing its picture changes the limbs grown from it too.
                    const Bark *bark = bark_of[t].texture.empty() || bark_of[t].v_per_unit <= 0.0f ? nullptr : &bark_of[t];
                    data::pack_models::Primitive limbs = GrowLimbs(tips, lobes, sides, steps, bark);
                    limbs.material = tree.made->limb_material;
                    return game::pack_model_draw::Extra(tree.made->near, std::move(limbs), bark != nullptr ? std::optional<std::string>(bark->texture) : std::nullopt);
                };
                tree.limbs = grow(tree.fit, 6, 7);
                // Swaying from its trunk's lowest tip up, so where the limbs leave the game's trunk, which doesn't sway, they don't either.
                tree.sway_from = std::ranges::min(tips, {}, [](const Tip &tip) { return tip.at[1]; }).at[1];
                if (tree.made->far) {
                    tree.far_limbs = grow(tree.far_fit, 4, 4);
                }
                if (Tracing()) {
                    std::println(stderr, "crowns: a tree's limbs grown from {} tips of its trunk", tips.size());
                }
            }
        }
    }
    g_trunks.clear();
    g_waiting.clear();
    g_loading = false;
}

} // namespace dc::game::crowns
