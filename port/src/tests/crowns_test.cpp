// Generated tree crowns (game/crowns.hpp): a piece's crown cards found by their picture and region, split into stood-in strips of their own,
// and grouped into trees, on a small visual made here.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "crowns.hpp"
#include "render/draw3d.hpp"

namespace {

using dc::game::crowns::CardFrame;
using dc::game::crowns::FrameOf;
using dc::game::crowns::Rule;
using dc::game::crowns::SplitCards;

// A triangle at x..x+1, y..y+1 on uvs u..u+0.1 (all three corners there).
void Triangle(dc::render::Draw3DVisual &visual, float x, float y, float u) {
    const auto first = static_cast<std::uint32_t>(visual.vertices.size());
    const std::array<std::array<float, 2>, 3> corners = {{{0, 0}, {1, 0}, {0, 1}}};
    for (const auto &c : corners) {
        gfx::Vertex3D vertex{};
        vertex.position[0] = x + c[0];
        vertex.position[1] = y + c[1];
        vertex.uv[0] = u + 0.1f * c[0];
        vertex.uv[1] = 0.1f * c[1];
        visual.vertices.push_back(vertex);
    }
    visual.indices.insert(visual.indices.end(), {first, first + 1, first + 2});
}

dc::render::Draw3DStrip Strip(int texture, std::uint32_t first, std::uint32_t count) {
    dc::render::Draw3DStrip strip;
    strip.texture = texture;
    strip.first_index = first;
    strip.index_count = count;
    return strip;
}

std::string Picture(int texture) {
    return texture == 5 ? "textures/atlas" : "textures/other";
}

const std::vector<Rule> kRules = {{.picture = "textures/atlas", .region = {0.5f, 0.0f, 1.0f, 0.5f}, .model = "crown.gltf"}};

TEST(Crowns, CardsAreSplitIntoStoodInStripsAndGroupedIntoTrees) {
    dc::render::Draw3DVisual visual;
    Triangle(visual, 0.0f, 0.0f, 0.1f);   // the trunk, on the atlas's other half
    Triangle(visual, 0.0f, 5.0f, 0.6f);   // a crown's card
    Triangle(visual, 0.5f, 5.5f, 0.7f);   // another overlapping it: the same tree
    Triangle(visual, 10.0f, 5.0f, 0.6f);  // a second tree
    Triangle(visual, 3.0f, 0.0f, 0.6f);   // the crown's picture on another texture: not a card
    visual.strips = {Strip(5, 0, 12), Strip(7, 12, 3)};
    visual.mdt_materials = {2, 3};

    const auto trees = SplitCards(visual, kRules, Picture);
    ASSERT_EQ(trees.size(), 2u);
    EXPECT_FLOAT_EQ(trees[0].low[0] + trees[1].low[0], 10.0f) << "one tree from x 0, one from x 10";
    for (const auto &tree : trees) {
        EXPECT_EQ(tree.rule, 0);
        EXPECT_FLOAT_EQ(tree.low[1], 5.0f);
        EXPECT_FLOAT_EQ(tree.high[1], tree.low[0] == 0.0f ? 6.5f : 6.0f);
    }
    ASSERT_EQ(visual.strips.size(), 4u);
    EXPECT_FALSE(visual.strips[0].stood_in);
    EXPECT_EQ(visual.strips[0].index_count, 3u) << "the trunk stays where it was";
    // Each tree's cards a strip of their own, stood in as that tree's part.
    for (std::size_t part = 0; part < 2; part++) {
        const auto &cut = visual.strips[1 + part];
        EXPECT_TRUE(cut.stood_in);
        EXPECT_EQ(cut.stood_in_part, static_cast<std::int32_t>(part));
        EXPECT_EQ(cut.index_count, trees[part].low[0] == 0.0f ? 6u : 3u) << "two cards in the near tree, one in the far";
        EXPECT_EQ(cut.texture, 5);
    }
    EXPECT_EQ(visual.strips[1].first_index, 3u);
    EXPECT_FALSE(visual.strips[3].stood_in);
    EXPECT_EQ(visual.strips[3].first_index, 12u);
    EXPECT_EQ(visual.indices.size(), 15u);
    EXPECT_EQ(visual.mdt_materials, (std::vector<std::int32_t>{2, 2, 2, 3})) << "each strip keeps its material";
}

// One picture holding several crowns: each card is its own region's, and cards that touch are one tree whichever crowns they show (Norune's
// crown over another's under-layer), the crown of the most of its cards.
TEST(Crowns, APictureMayHoldSeveralCrowns) {
    const std::vector<Rule> rules = {{.picture = "textures/atlas", .region = {0.5f, 0.0f, 1.0f, 0.5f}, .model = "big.gltf"},
                                     {.picture = "textures/atlas", .region = {0.0f, 0.5f, 0.25f, 0.75f}, .model = "small.gltf"}};
    dc::render::Draw3DVisual visual;
    Triangle(visual, 0.0f, 5.0f, 0.6f);   // the big crown
    Triangle(visual, 0.5f, 5.0f, 0.0f);   // the small one's, on uvs 0..0.1 by 0..0.1: in neither region
    Triangle(visual, 0.2f, 4.5f, 0.0f);   // another of the small one's
    Triangle(visual, 20.0f, 5.0f, 0.0f);  // a small crown's tree of its own
    visual.strips = {Strip(5, 0, 12)};
    for (auto &vertex : visual.vertices) {
        if (vertex.uv[0] < 0.2f) {
            vertex.uv[1] += 0.55f;        // now within the small crown's region
        }
    }
    const auto trees = SplitCards(visual, rules, Picture);
    ASSERT_EQ(trees.size(), 2u) << "the touching cards one tree, the far one another";
    for (const auto &tree : trees) {
        EXPECT_EQ(tree.rule, 1) << "the small crown's: most of each tree's cards";
    }
    ASSERT_EQ(visual.strips.size(), 2u) << "every card stood in, a strip for each tree";
    EXPECT_TRUE(visual.strips[0].stood_in);
    EXPECT_TRUE(visual.strips[1].stood_in);
    EXPECT_NE(visual.strips[0].stood_in_part, visual.strips[1].stood_in_part);
}

float Distance(const std::array<float, 3> &a, const std::array<float, 3> &b) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

// A tube between two rings of six corners round two points: a piece of trunk or branch.
void Tube(std::vector<dc::game::crowns::Triangle> &triangles, std::array<float, 3> from, float from_radius, std::array<float, 3> to, float to_radius) {
    const auto corner = [](const std::array<float, 3> &at, float radius, int k) {
        const float angle = 6.2831853f * static_cast<float>(k % 6) / 6.0f;
        return std::array<float, 3>{at[0] + radius * std::cos(angle), at[1], at[2] + radius * std::sin(angle)};
    };
    for (int k = 0; k < 6; k++) {
        const auto a = corner(from, from_radius, k);
        const auto b = corner(from, from_radius, k + 1);
        const auto c = corner(to, to_radius, k);
        const auto d = corner(to, to_radius, k + 1);
        triangles.push_back({a, c, b});
        triangles.push_back({b, c, d});
    }
}

// A trunk 10 tall, 1 thick, its rings at 0, 5 and 10, and a branch forking off it lower down, ending higher, beside it: two tips (a fork's
// branch's end as well as its trunk's top), the branch's first, each its own way and thickness; no ring partway up.
TEST(Crowns, ATreesTipsAreItsTrunksAndBranchesEnds) {
    std::vector<dc::game::crowns::Triangle> triangles;
    Tube(triangles, {0, 0, 0}, 1.0f, {0, 5, 0}, 0.9f);
    Tube(triangles, {0, 5, 0}, 0.9f, {0, 10, 0}, 0.8f);
    Tube(triangles, {0, 5, 0}, 0.9f, {1.5f, 7, 0}, 0.5f);
    Tube(triangles, {1.5f, 7, 0}, 0.5f, {3.5f, 9.5f, 0}, 0.4f);
    const auto tips = dc::game::crowns::Tips(triangles);
    ASSERT_EQ(tips.size(), 2u);
    EXPECT_NEAR(tips[0].at[1], 10.0f, 1e-4f) << "the trunk's top, the highest";
    EXPECT_NEAR(tips[0].at[0], 0.0f, 0.05f) << "its ring's middle";
    EXPECT_GT(tips[0].toward[1], 0.9f) << "growing up";
    EXPECT_NEAR(tips[1].at[1], 9.5f, 1e-4f) << "the fork's branch's end, though lower and near the trunk";
    EXPECT_NEAR(tips[1].at[0], 3.5f, 0.05f) << "its ring's middle";
    EXPECT_NEAR(tips[0].thickness, 0.8f, 0.05f);
    EXPECT_NEAR(tips[1].thickness, 0.4f, 0.05f);
    EXPECT_GT(tips[1].toward[0], 0.3f) << "growing out the way the branch leans";
    EXPECT_GT(tips[0].thickness, tips[1].thickness) << "the trunk thicker than the branch";
    EXPECT_TRUE(dc::game::crowns::Tips(std::vector<dc::game::crowns::Triangle>(1)).empty()) << "no height";
    // A flat card of a trunk (the game's farther trees): its top edge's middle, growing up.
    const std::vector<dc::game::crowns::Triangle> card = {{{{-1, 0, 0}, {1, 0, 0}, {1, 10, 0}}}, {{{-1, 0, 0}, {1, 10, 0}, {-1, 10, 0}}}};
    const auto card_tips = dc::game::crowns::Tips(card);
    ASSERT_EQ(card_tips.size(), 1u);
    EXPECT_NEAR(card_tips[0].at[0], 0.0f, 1e-4f);
    EXPECT_NEAR(card_tips[0].at[1], 10.0f, 1e-4f);
    EXPECT_GT(card_tips[0].toward[1], 0.99f);
}

// Limbs from a tip into each lobe, branching: the nearer lobe's limb from the tip, the farther one's forking from the end of that limb (it's
// nearer than the tip), thinner.
TEST(Crowns, LimbsBranchFromTheTipsIntoTheLobes) {
    const std::vector<dc::game::crowns::Tip>    tips = {{.at = {0, 10, 0}, .toward = {0, 1, 0}, .thickness = 1.0f}};
    const std::vector<std::array<float, 4>>     lobes = {{4, 16, 0, 2}, {-3, 15, 2, 2}};
    const auto limbs = dc::game::crowns::GrowLimbs(tips, lobes, 6, 7);
    ASSERT_EQ(limbs.positions.size(), 2u * 8u * 7u);
    EXPECT_EQ(limbs.indices.size(), 2u * 7u * 6u * 6u);
    EXPECT_EQ(limbs.normals.size(), limbs.positions.size());
    EXPECT_EQ(limbs.uvs.size(), limbs.positions.size());
    EXPECT_EQ(limbs.occlusion.size(), limbs.positions.size());
    const auto ring_middle = [&](std::size_t limb, std::size_t ring) {
        std::array<float, 3> middle{};
        for (std::size_t k = 0; k < 6; k++) {
            const auto &p = limbs.positions[(limb * 8u + ring) * 7u + k];
            middle = {middle[0] + p[0] / 6.0f, middle[1] + p[1] / 6.0f, middle[2] + p[2] / 6.0f};
        }
        return middle;
    };
    // The first: round the tip, a little inside it, nearly as thick; most of the way (0.8) to the nearer lobe's middle.
    for (std::size_t k = 0; k < 7; k++) {
        EXPECT_NEAR(std::hypot(limbs.positions[k][0], limbs.positions[k][2]), 0.9f, 0.05f) << "nearly the tip's thickness";
    }
    EXPECT_NEAR(ring_middle(0, 0)[1], 9.1f, 0.05f);
    const auto first_end = ring_middle(0, 7);
    EXPECT_NEAR(first_end[0], -2.4f, 0.05f);
    EXPECT_NEAR(first_end[1], 14.0f, 0.05f);
    EXPECT_NEAR(first_end[2], 1.6f, 0.05f);
    // The second forks from the first's end, most of the way to the farther lobe's middle, thinner.
    EXPECT_LT(Distance(ring_middle(1, 0), first_end), 0.5f);
    const auto second_end = ring_middle(1, 7);
    EXPECT_NEAR(second_end[0], 2.72f, 0.05f);
    EXPECT_NEAR(second_end[1], 15.6f, 0.05f);
    const auto &rim = limbs.positions[8u * 7u];
    EXPECT_LT(Distance(rim, ring_middle(1, 0)), 0.5f) << "thinner than the trunk's limb";
    EXPECT_TRUE(dc::game::crowns::GrowLimbs({}, lobes, 6, 7).positions.empty());
}

// In the trunk's own bark: every uv within the trunk's box of its picture, round each limb across its width, along it there and back.
TEST(Crowns, LimbsTakeTheTrunksBark) {
    const std::vector<dc::game::crowns::Tip> tips = {{.at = {0, 10, 0}, .toward = {0, 1, 0}, .thickness = 1.0f}};
    const std::vector<std::array<float, 4>>  lobes = {{4, 26, 0, 2}};
    const dc::game::crowns::Bark             bark{.texture = "e01t01", .uv = {0.1f, 0.5f, 0.2f, 1.0f}, .v_per_unit = 0.05f};
    const auto limbs = dc::game::crowns::GrowLimbs(tips, lobes, 6, 7, &bark);
    ASSERT_FALSE(limbs.uvs.empty());
    float lowest_v = 1.0f;
    for (const auto &uv : limbs.uvs) {
        EXPECT_GE(uv[0], 0.1f - 1e-5f);
        EXPECT_LE(uv[0], 0.2f + 1e-5f);
        EXPECT_GE(uv[1], 0.5f - 1e-5f);
        EXPECT_LE(uv[1], 1.0f + 1e-5f);
        lowest_v = std::min(lowest_v, uv[1]);
    }
    EXPECT_FLOAT_EQ(limbs.uvs[0][0], 0.1f) << "round it from the box's one side";
    EXPECT_FLOAT_EQ(limbs.uvs[6][0], 0.2f) << "to its other";
    EXPECT_FLOAT_EQ(limbs.uvs[0][1], 1.0f) << "starting at the box's foot (v falling as it rises)";
    ASSERT_EQ(limbs.colours.size(), limbs.positions.size()) << "the trunk's colour";
    dc::game::crowns::Bark rising = bark;
    rising.v_up = true;
    rising.colour = {0.8f, 0.7f, 0.6f, 1.0f};
    const auto up = dc::game::crowns::GrowLimbs(tips, lobes, 6, 7, &rising);
    EXPECT_FLOAT_EQ(up.uvs[0][1], 0.5f) << "v rising as it rises: from the box's other end";
    EXPECT_FLOAT_EQ(up.colours[0][0], 0.8f);
    EXPECT_LT(lowest_v, 0.75f) << "a limb some 13 long goes about 0.65 of v at 0.05 a unit, turning back at the box's top";
}

// A rule taken only where it joins another's: a palm's curling fronds go with its crown; alone (the ground fern the picture also makes),
// left as the game's. And a flat lie of cards (a star on the ground) is no plant.
TEST(Crowns, JoiningCardsAndFlatLiesAreLeft) {
    std::vector<Rule> rules = {{.picture = "textures/atlas", .region = {0.5f, 0.0f, 1.0f, 0.5f}, .model = "palm.gltf"},
                               {.picture = "textures/atlas", .region = {0.0f, 0.5f, 0.25f, 0.75f}, .model = "palm.gltf", .only_joining = true}};
    dc::render::Draw3DVisual visual;
    Triangle(visual, 0.0f, 5.0f, 0.6f);   // the palm's frond
    Triangle(visual, 0.5f, 5.0f, 0.0f);   // its curling frond, joining it
    Triangle(visual, 20.0f, 0.0f, 0.0f);  // a ground fern of curling fronds alone
    visual.strips = {Strip(5, 0, 9)};
    for (std::size_t v = 3; v < 9; v++) {
        visual.vertices[v].uv[1] += 0.55f;
    }
    const auto trees = SplitCards(visual, rules, Picture);
    ASSERT_EQ(trees.size(), 1u) << "the palm; the fern left";
    EXPECT_EQ(trees[0].rule, 0) << "the standing rule's";
    EXPECT_FLOAT_EQ(trees[0].low[0], 0.0f);
    ASSERT_EQ(visual.strips.size(), 2u);
    EXPECT_EQ(visual.strips[0].index_count, 3u) << "the fern kept as the game's";
    EXPECT_EQ(visual.strips[1].index_count, 6u);
    EXPECT_TRUE(visual.strips[1].stood_in);

    dc::render::Draw3DVisual flat;
    gfx::Vertex3D            corner{};
    for (const auto &[x, z] : std::array<std::array<float, 2>, 3>{{{0, 0}, {10, 0}, {0, 10}}}) {
        corner.position[0] = x;
        corner.position[2] = z;
        corner.uv[0] = 0.6f + x / 100.0f;
        corner.uv[1] = z / 100.0f;
        flat.vertices.push_back(corner);
    }
    flat.indices = {0, 1, 2};
    flat.strips = {Strip(5, 0, 3)};
    EXPECT_TRUE(SplitCards(flat, rules, Picture).empty()) << "a star laid flat";
    EXPECT_FALSE(flat.strips[0].stood_in);
}

// Palms close together (Muska Lacka's): each crown's fronds one piece, joined at their hub, reaching into the other's box. A by_corners rule
// takes each piece as a plant of its own, where overlapping boxes made them one; a curling frond (only_joining) over both joins the nearer.
TEST(Crowns, PalmsCloseTogetherStayApartByTheirCorners) {
    std::vector<Rule> rules = {{.picture = "textures/atlas", .region = {0.5f, 0.0f, 1.0f, 0.5f}, .model = "palm.gltf", .by_corners = true},
                               {.picture = "textures/atlas", .region = {0.0f, 0.5f, 0.25f, 0.75f}, .model = "palm.gltf", .only_joining = true}};
    // A crown at x = 0 and another at x = 6: four fronds from each hub, 4 long, so their boxes overlap between x 2 and 4.
    const auto palms = [] {
        dc::render::Draw3DVisual visual;
        for (const float hub : {0.0f, 6.0f}) {
            for (const float way : {-1.0f, 1.0f}) {
                for (const float side : {-1.0f, 1.0f}) {
                    const auto first = static_cast<std::uint32_t>(visual.vertices.size());
                    const std::array<std::array<float, 3>, 3> corners = {{{hub, 10.0f, 0.0f}, {hub + way * 4.0f, 9.0f, side}, {hub + way * 4.0f, 8.0f, 0.0f}}};
                    for (std::size_t c = 0; c < 3; c++) {
                        gfx::Vertex3D vertex{};
                        for (std::size_t a = 0; a < 3; a++) {
                            vertex.position[a] = corners[c][a];
                        }
                        vertex.uv[0] = 0.6f + 0.1f * static_cast<float>(c);
                        vertex.uv[1] = 0.1f * static_cast<float>(c);
                        visual.vertices.push_back(vertex);
                    }
                    visual.indices.insert(visual.indices.end(), {first, first + 1, first + 2});
                }
            }
        }
        Triangle(visual, 3.6f, 8.5f, 0.0f); // a curling frond between them, nearer the second's middle
        for (std::size_t v = visual.vertices.size() - 3; v < visual.vertices.size(); v++) {
            visual.vertices[v].uv[1] += 0.55f;
        }
        visual.strips = {Strip(5, 0, static_cast<std::uint32_t>(visual.indices.size()))};
        return visual;
    };
    dc::render::Draw3DVisual apart = palms();
    auto trees = SplitCards(apart, rules, Picture);
    ASSERT_EQ(trees.size(), 2u) << "two palms, not one";
    std::ranges::sort(trees, {}, [](const auto &tree) { return tree.low[0]; });
    EXPECT_FLOAT_EQ(trees[0].low[0], -4.0f);
    EXPECT_FLOAT_EQ(trees[0].high[0], 4.0f) << "the first palm's fronds only";
    EXPECT_FLOAT_EQ(trees[1].low[0], 2.0f);
    EXPECT_FLOAT_EQ(trees[1].high[0], 10.0f);
    EXPECT_EQ(trees[1].rule, 0) << "the crown's rule, the curling frond with it";

    rules[0].by_corners = false;
    dc::render::Draw3DVisual merged = palms();
    EXPECT_EQ(SplitCards(merged, rules, Picture).size(), 1u) << "by their boxes, one wide tree";
}

// A card of grass as two triangles: its corners a, b along its dense edge (v 1, the picture's foot) and c, d across the band from them (v
// 0.5), u 0 to 1 along it.
dc::game::crowns::RockPart GrassCard(std::array<float, 3> a, std::array<float, 3> b, std::array<float, 3> c, std::array<float, 3> d) {
    dc::game::crowns::RockPart part;
    part.positions = {a, b, c, a, c, d};
    part.uvs = {{0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.5f}, {0.0f, 1.0f}, {1.0f, 0.5f}, {0.0f, 0.5f}};
    return part;
}

// A fringe's tufts stand straight up along a card's dense edge, sized to the band: on a wall's card one row at its foot; on a card lying
// flat a second, sparser row of smaller tufts out across the band.
TEST(Crowns, AFringeStandsTuftsAlongItsDenseEdge) {
    using dc::game::crowns::FringeTufts;
    // Up a wall: its foot along x at y 0, the band 10 high.
    const auto wall = FringeTufts(GrassCard({0, 0, 0}, {20, 0, 0}, {20, 10, 0}, {0, 10, 0}));
    ASSERT_FALSE(wall.empty());
    const float size = dc::game::crowns::kFringeUpright * 10.0f;
    const float wanted = 20.0f / (dc::game::crowns::kFringeSpacing * size);
    EXPECT_GE(static_cast<float>(wall.size()), std::floor(wanted));
    EXPECT_LE(static_cast<float>(wall.size()), std::floor(wanted) + 1.0f);
    for (const auto &tuft : wall) {
        EXPECT_FLOAT_EQ(tuft.from[1], 0.0f) << "at the wall's foot";
        EXPECT_NEAR(tuft.from[2], 0.0f, 1e-4f);
        EXPECT_GE(tuft.from[0], 0.0f);
        EXPECT_LE(tuft.from[0], 20.0f);
        EXPECT_FLOAT_EQ(tuft.to[0], tuft.from[0]) << "straight up";
        EXPECT_FLOAT_EQ(tuft.to[2], tuft.from[2]);
        EXPECT_GE(tuft.to[1] - tuft.from[1], 0.8f * size - 1e-4f);
        EXPECT_LE(tuft.to[1] - tuft.from[1], 1.2f * size + 1e-4f);
        EXPECT_NEAR(tuft.across[1], 0.0f, 1e-6f) << "turned about the up axis";
    }
    // Lying flat: its dense edge along x at z 0, the band running out to z 20.
    const auto apron = FringeTufts(GrassCard({0, 0, 0}, {20, 0, 0}, {20, 0, 20}, {0, 0, 20}));
    ASSERT_GT(apron.size(), 1u);
    std::size_t out = 0;
    for (const auto &tuft : apron) {
        EXPECT_FLOAT_EQ(tuft.from[1], 0.0f) << "on the ground";
        EXPECT_GT(tuft.to[1], tuft.from[1]) << "standing up off it";
        out += tuft.from[2] > 1.0f;
    }
    EXPECT_GT(out, 0u) << "a row out across the band";
    EXPECT_LT(out, apron.size() - out) << "sparser than the one at its edge";
    dc::game::crowns::RockPart flat_v = GrassCard({0, 0, 0}, {20, 0, 0}, {20, 10, 0}, {0, 10, 0});
    for (auto &uv : flat_v.uvs) {
        uv[1] = 1.0f;
    }
    EXPECT_TRUE(FringeTufts(flat_v).empty()) << "no span of v: no way the band runs";
    // A strip of two cards round a corner (an L at a pillar's foot): its tufts along each card's foot, none cut across the corner.
    dc::game::crowns::RockPart corner = GrassCard({0, 0, 0}, {20, 0, 0}, {20, 10, 0}, {0, 10, 0});
    const dc::game::crowns::RockPart side = GrassCard({20, 0, 0}, {20, 0, 20}, {20, 10, 20}, {20, 10, 0});
    corner.positions.insert(corner.positions.end(), side.positions.begin(), side.positions.end());
    corner.uvs.insert(corner.uvs.end(), side.uvs.begin(), side.uvs.end());
    const auto round = FringeTufts(corner);
    ASSERT_FALSE(round.empty());
    for (const auto &tuft : round) {
        EXPECT_TRUE(std::abs(tuft.from[2]) < 1e-3f || std::abs(tuft.from[0] - 20.0f) < 1e-3f) << "on one of the two feet";
    }
}

// An upright card from (x, 0, z) along (dx, 0, dz), 1.5 high, on the atlas's crown.
void Upright(dc::render::Draw3DVisual &visual, float x, float z, float dx, float dz) {
    const auto first = static_cast<std::uint32_t>(visual.vertices.size());
    const std::array<std::array<float, 3>, 3> corners = {{{x, 0.0f, z}, {x + dx, 0.0f, z + dz}, {x, 1.5f, z}}};
    for (std::size_t c = 0; c < 3; c++) {
        gfx::Vertex3D vertex{};
        for (std::size_t a = 0; a < 3; a++) {
            vertex.position[a] = corners[c][a];
        }
        vertex.uv[0] = 0.6f + 0.1f * static_cast<float>(c == 1);
        vertex.uv[1] = 0.1f * static_cast<float>(c == 2);
        visual.vertices.push_back(vertex);
    }
    visual.indices.insert(visual.indices.end(), {first, first + 1, first + 2});
}

// Rows of bushes meeting at a corner (Wise Owl Forest's along its rooms' edges) touch at their ends: they're cut into plants along the rows,
// not fitted as one filling the corner between them; a straight row stays whole (cut into lengths later, as a hedge).
TEST(Crowns, RowsMeetingAtACornerAreCutIntoPlants) {
    dc::render::Draw3DVisual corner;
    for (int k = 0; k < 10; k++) {
        Upright(corner, static_cast<float>(k), 0.0f, 2.0f, 0.0f);   // a row along x
        Upright(corner, 0.0f, static_cast<float>(k), 0.0f, 2.0f);   // and one along z, from the same corner
    }
    corner.strips = {Strip(5, 0, static_cast<std::uint32_t>(corner.indices.size()))};
    const auto plants = SplitCards(corner, kRules, Picture);
    ASSERT_GT(plants.size(), 2u);
    for (const auto &plant : plants) {
        EXPECT_FALSE(plant.high[0] - plant.low[0] > 6.0f && plant.high[2] - plant.low[2] > 6.0f) << "none filling the corner";
    }
    for (const auto &strip : corner.strips) {
        EXPECT_TRUE(strip.stood_in);
    }
    EXPECT_EQ(corner.strips.size(), plants.size()) << "a part for each";

    dc::render::Draw3DVisual row;
    for (int k = 0; k < 10; k++) {
        Upright(row, static_cast<float>(k), 0.0f, 2.0f, 0.0f);
    }
    row.strips = {Strip(5, 0, static_cast<std::uint32_t>(row.indices.size()))};
    ASSERT_EQ(SplitCards(row, kRules, Picture).size(), 1u);
}

// A card as two triangles sharing an edge: from (x, y0) to (x, y1) in the xy plane, 2 wide; its v rising with y (the picture runs up it), u
// with x.
void Card(dc::render::Draw3DVisual &visual, float x, float y0, float y1) {
    const auto first = static_cast<std::uint32_t>(visual.vertices.size());
    const std::array<std::array<float, 4>, 4> corners = {{{x, y0, 0.6f, 0.1f}, {x + 2.0f, y0, 0.7f, 0.1f}, {x + 2.0f, y1, 0.7f, 0.4f}, {x, y1, 0.6f, 0.4f}}};
    for (const auto &c : corners) {
        gfx::Vertex3D vertex{};
        vertex.position[0] = c[0];
        vertex.position[1] = c[1];
        vertex.uv[0] = c[2];
        vertex.uv[1] = c[3];
        visual.vertices.push_back(vertex);
    }
    visual.indices.insert(visual.indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
}

// A strand's cards (each_card) are one plant however far apart, each card its own: its two triangles one card, its ends the middles of its low
// v's edge and its high v's, across the way u grows.
TEST(Crowns, EachCardIsLaidAlongItself) {
    std::vector<Rule> rules = kRules;
    rules[0].each_card = true;
    dc::render::Draw3DVisual visual;
    Card(visual, 0.0f, 0.0f, 10.0f);
    Card(visual, 0.0f, 10.0f, 20.0f);   // the next card of its chain
    Card(visual, 50.0f, 0.0f, 10.0f);   // a strand far off: the same plant
    visual.strips = {Strip(5, 0, static_cast<std::uint32_t>(visual.indices.size()))};
    const auto trees = SplitCards(visual, rules, Picture);
    ASSERT_EQ(trees.size(), 1u);
    ASSERT_EQ(trees[0].cards.size(), 3u);
    const auto &card = trees[0].cards[0];
    EXPECT_FLOAT_EQ(card.from[0], 1.0f);
    EXPECT_FLOAT_EQ(card.from[1], 0.0f);
    EXPECT_FLOAT_EQ(card.to[1], 10.0f) << "from its low v's end to its high v's";
    EXPECT_FLOAT_EQ(card.across[0], 1.0f) << "the way u grows";
    EXPECT_FLOAT_EQ(trees[0].cards[1].from[1], 10.0f) << "a chain's next card starts where the last ends";
    ASSERT_EQ(visual.strips.size(), 1u);
    EXPECT_TRUE(visual.strips[0].stood_in);
}

// A chain's next card shares an end with a card (the same v), never its diagonal: whatever order their triangles come in, each card keeps
// its own two. A lone triangle's end with two corners is its end.
TEST(Crowns, StrandCardsPairAcrossTheirDiagonalAndLoneTrianglesKeepTheirEnds) {
    std::vector<Rule> rules = kRules;
    rules[0].each_card = true;
    dc::render::Draw3DVisual visual;
    Card(visual, 0.0f, 0.0f, 10.0f);
    Card(visual, 0.0f, 10.0f, 20.0f);
    // The first card's second triangle first, the next card's first triangle before the first card's first.
    visual.indices = {0, 2, 3, 4, 5, 6, 0, 1, 2, 4, 6, 7};
    visual.strips = {Strip(5, 0, static_cast<std::uint32_t>(visual.indices.size()))};
    auto trees = SplitCards(visual, rules, Picture);
    ASSERT_EQ(trees.size(), 1u);
    ASSERT_EQ(trees[0].cards.size(), 2u);
    for (const auto &card : trees[0].cards) {
        EXPECT_FLOAT_EQ(card.to[1] - card.from[1], 10.0f) << "each card its own length, not paired across the joint";
    }

    dc::render::Draw3DVisual lone;
    const std::array<std::array<float, 4>, 3> corners = {{{0.0f, 0.0f, 0.6f, 0.1f}, {2.0f, 0.0f, 0.7f, 0.1f}, {1.0f, 10.0f, 0.65f, 0.4f}}};
    for (const auto &c : corners) {
        gfx::Vertex3D vertex{};
        vertex.position[0] = c[0];
        vertex.position[1] = c[1];
        vertex.uv[0] = c[2];
        vertex.uv[1] = c[3];
        lone.vertices.push_back(vertex);
    }
    lone.indices = {0, 1, 2};
    lone.strips = {Strip(5, 0, 3)};
    trees = SplitCards(lone, rules, Picture);
    ASSERT_EQ(trees.size(), 1u);
    ASSERT_EQ(trees[0].cards.size(), 1u);
    EXPECT_FLOAT_EQ(trees[0].cards[0].from[0], 1.0f) << "its two low corners' middle";
    EXPECT_FLOAT_EQ(trees[0].cards[0].from[1], 0.0f);
    EXPECT_FLOAT_EQ(trees[0].cards[0].to[1], 10.0f);
}

// A strand's model lies along its card, x against u; a hanging one's x is straight down whichever way the card slopes, turning to the
// card's own x as it nears upright; every frame right-handed, so a tube never turns inside out.
TEST(Crowns, AHangingStrandsXIsStraightDown) {
    const auto det = [](const CardFrame &f) {
        const auto &[x, y, z] = f.axes;
        return x[0] * (y[1] * z[2] - y[2] * z[1]) + x[1] * (y[2] * z[0] - y[0] * z[2]) + x[2] * (y[0] * z[1] - y[1] * z[0]);
    };
    const float slope = std::sqrt(0.5f);
    const dc::game::crowns::Card sloping{.from = {0.0f, 0.0f, 0.0f}, .to = {2.0f, 2.0f, 0.0f}, .across = {slope, -slope, 0.0f}};
    const auto plain = FrameOf(sloping, false);
    ASSERT_TRUE(plain);
    EXPECT_FLOAT_EQ(plain->length, 2.0f * std::sqrt(2.0f));
    EXPECT_NEAR(plain->axes[0][0], -slope, 1e-5f) << "against u";
    EXPECT_NEAR(plain->axes[0][1], slope, 1e-5f);
    EXPECT_GT(det(*plain), 0.0f);
    const auto hung = FrameOf(sloping, true);
    ASSERT_TRUE(hung);
    EXPECT_NEAR(hung->axes[0][0], 0.0f, 1e-5f);
    EXPECT_NEAR(hung->axes[0][1], -1.0f, 1e-5f) << "straight down";
    EXPECT_NEAR(hung->axes[1][0], slope, 1e-5f) << "still along the card";
    EXPECT_GT(det(*hung), 0.0f) << "right-handed";
    // Upright: down along the card would lay what hangs onto it; it keeps the card's own x.
    const dc::game::crowns::Card upright{.from = {0.0f, 0.0f, 0.0f}, .to = {0.0f, 3.0f, 0.0f}, .across = {1.0f, 0.0f, 0.0f}};
    const auto up = FrameOf(upright, true);
    ASSERT_TRUE(up);
    EXPECT_NEAR(up->axes[0][0], -1.0f, 1e-5f);
    EXPECT_GT(det(*up), 0.0f);
    // Nearly upright: halfway from down to the card's own x, still right-handed.
    const float rise = 0.875f;
    const float flat = std::sqrt(1.0f - rise * rise);
    const dc::game::crowns::Card steep{.from = {0.0f, 0.0f, 0.0f}, .to = {0.0f, rise, flat}, .across = {1.0f, 0.0f, 0.0f}};
    const auto half = FrameOf(steep, true);
    ASSERT_TRUE(half);
    EXPECT_NEAR(half->axes[0][0], -std::sqrt(0.5f), 1e-5f) << "halfway to the card's own x";
    EXPECT_NEAR(half->axes[0][1], -std::sqrt(0.5f), 1e-5f) << "halfway from down";
    EXPECT_GT(det(*half), 0.0f);
    EXPECT_FALSE(FrameOf(dc::game::crowns::Card{}, true)) << "a card of no length";
}

// A chain of strand cards curves through its joints: each joint's way halfway between the two cards', whichever way round the next card runs;
// a free end or a sharp corner keeps the card's own way; the curve through a card meets its ends leaving them those ways, and runs straight
// on beyond them.
TEST(Crowns, AChainOfStrandCardsCurvesThroughItsJoints) {
    using dc::game::crowns::Card;
    const std::vector<Card> cards = {
        {.from = {0.0f, 0.0f, 0.0f}, .to = {10.0f, 0.0f, 0.0f}},
        {.from = {20.0f, -10.0f, 0.0f}, .to = {10.0f, 0.0f, 0.0f}}, // the next, its v the other way: turning 45 degrees down
        {.from = {20.0f, -10.0f, 0.0f}, .to = {20.0f, -10.0f, 10.0f}}, // a sharp corner (90 degrees on from the second)
    };
    const auto ends = dc::game::crowns::ChainTangents(cards);
    ASSERT_EQ(ends.size(), 3u);
    EXPECT_NEAR(ends[0].from[0], 1.0f, 1e-5f) << "a free end: its own way";
    const float half = std::cos(0.5f * 0.7853982f);
    EXPECT_NEAR(ends[0].to[0], half, 1e-5f) << "halfway to the next card's way";
    EXPECT_NEAR(ends[0].to[1], -std::sin(0.5f * 0.7853982f), 1e-5f);
    EXPECT_NEAR(ends[1].to[0], -half, 1e-5f) << "the same joint, the second card's way round";
    EXPECT_NEAR(ends[1].from[0], -std::sqrt(0.5f), 1e-5f) << "a sharp corner: its own way";
    EXPECT_NEAR(ends[2].from[2], 1.0f, 1e-5f);

    const auto start = dc::game::crowns::AlongCurve(cards[0], ends[0], 0.0f);
    const auto end = dc::game::crowns::AlongCurve(cards[0], ends[0], 1.0f);
    EXPECT_NEAR(start.at[0], 0.0f, 1e-4f);
    EXPECT_NEAR(end.at[0], 10.0f, 1e-4f);
    EXPECT_NEAR(end.at[1], 0.0f, 1e-4f);
    EXPECT_NEAR(end.way[0], ends[0].to[0], 1e-4f) << "leaving its end the joint's way";
    EXPECT_NEAR(end.way[1], ends[0].to[1], 1e-4f);
    const auto middle = dc::game::crowns::AlongCurve(cards[0], ends[0], 0.5f);
    EXPECT_GT(middle.at[1], 0.0f) << "bowing up, so as to come down into the joint";
    const auto past = dc::game::crowns::AlongCurve(cards[0], ends[0], 1.5f);
    EXPECT_NEAR(past.at[0], 10.0f + 5.0f * ends[0].to[0], 1e-3f) << "straight on beyond its end";
}

// A plant of one upright card (a tuft) knows the card's width across, whichever way the card faces; crossed cards don't.
TEST(Crowns, AOneCardPlantKnowsItsCardsWidth) {
    const auto card = [](dc::render::Draw3DVisual &visual, float ax, float az, float bx, float bz) {
        const auto first = static_cast<std::uint32_t>(visual.vertices.size());
        const std::array<std::array<float, 5>, 4> corners = {
            {{ax, 0.0f, az, 0.6f, 0.4f}, {bx, 0.0f, bz, 0.7f, 0.4f}, {bx, 6.0f, bz, 0.7f, 0.1f}, {ax, 6.0f, az, 0.6f, 0.1f}}};
        for (const auto &c : corners) {
            gfx::Vertex3D vertex{};
            vertex.position[0] = c[0];
            vertex.position[1] = c[1];
            vertex.position[2] = c[2];
            vertex.uv[0] = c[3];
            vertex.uv[1] = c[4];
            visual.vertices.push_back(vertex);
        }
        visual.indices.insert(visual.indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
    };
    const float r = 3.0f * std::sqrt(0.5f);
    dc::render::Draw3DVisual turned;
    card(turned, -r, -r, r, r); // 6 wide, turned 45 degrees
    turned.strips = {Strip(5, 0, static_cast<std::uint32_t>(turned.indices.size()))};
    auto trees = SplitCards(turned, kRules, Picture);
    ASSERT_EQ(trees.size(), 1u);
    EXPECT_NEAR(trees[0].flat_width, 6.0f, 1e-3f) << "the card's width, not its box's side";

    dc::render::Draw3DVisual crossed;
    card(crossed, -3.0f, 0.0f, 3.0f, 0.0f);
    card(crossed, 0.0f, -3.0f, 0.0f, 3.0f);
    crossed.strips = {Strip(5, 0, static_cast<std::uint32_t>(crossed.indices.size()))};
    trees = SplitCards(crossed, kRules, Picture);
    ASSERT_EQ(trees.size(), 1u);
    EXPECT_EQ(trees[0].flat_width, 0.0f) << "crossed cards say how far the plant spreads themselves";
}

TEST(Crowns, APieceWithoutCardsIsLeftAsItIs) {
    dc::render::Draw3DVisual visual;
    Triangle(visual, 0.0f, 0.0f, 0.1f);
    visual.strips = {Strip(5, 0, 3)};
    EXPECT_TRUE(SplitCards(visual, kRules, Picture).empty());
    ASSERT_EQ(visual.strips.size(), 1u);
    EXPECT_FALSE(visual.strips[0].stood_in);
    EXPECT_TRUE(SplitCards(visual, {}, Picture).empty()) << "no rules";
}

// A box's three faces (a game's fence board: its front, top and back, two triangles each), from (x0, y0, z0) to (x1, y1, z1), on uvs in the
// atlas's half the rule names.
void Board(dc::render::Draw3DVisual &visual, std::array<float, 3> low, std::array<float, 3> high) {
    const std::array<std::array<float, 3>, 4> faces[3] = {
        {{{low[0], low[1], low[2]}, {high[0], low[1], low[2]}, {high[0], high[1], low[2]}, {low[0], high[1], low[2]}}},
        {{{low[0], high[1], low[2]}, {high[0], high[1], low[2]}, {high[0], high[1], high[2]}, {low[0], high[1], high[2]}}},
        {{{low[0], low[1], high[2]}, {high[0], low[1], high[2]}, {high[0], high[1], high[2]}, {low[0], high[1], high[2]}}},
    };
    for (const auto &face : faces) {
        const auto first = static_cast<std::uint32_t>(visual.vertices.size());
        for (std::size_t k = 0; k < 4; k++) {
            gfx::Vertex3D vertex{};
            for (std::size_t a = 0; a < 3; a++) {
                vertex.position[a] = face[k][a];
            }
            vertex.uv[0] = 0.6f + 0.1f * static_cast<float>(k % 2);
            vertex.uv[1] = 0.1f + 0.1f * static_cast<float>(k / 2);
            visual.vertices.push_back(vertex);
        }
        visual.indices.insert(visual.indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
    }
}

// A poles rule's parts each a pole along its longest way: a level rail and an upright post, apart, two poles of one plant; each as thick as
// it is across, its middle across where its faces' box is.
TEST(Crowns, PolesAreLaidAlongEachPart) {
    std::vector<Rule> rules = kRules;
    rules[0].poles = true;
    dc::render::Draw3DVisual visual;
    Board(visual, {0.0f, 10.0f, 0.0f}, {30.0f, 12.0f, 4.0f}); // a rail: 30 long, 2 high, 4 deep
    Board(visual, {40.0f, 0.0f, 0.0f}, {42.0f, 10.0f, 2.0f}); // a post: 10 tall, 2 by 2
    visual.strips = {Strip(5, 0, static_cast<std::uint32_t>(visual.indices.size()))};
    const auto trees = SplitCards(visual, rules, Picture);
    ASSERT_EQ(trees.size(), 1u);
    ASSERT_EQ(trees[0].poles.size(), 2u);
    for (const auto &pole : trees[0].poles) {
        const float length = std::hypot(pole.to[0] - pole.from[0], pole.to[1] - pole.from[1], pole.to[2] - pole.from[2]);
        if (pole.from[0] < 35.0f) {
            EXPECT_NEAR(length, 30.0f, 1e-3f) << "the rail end to end";
            EXPECT_NEAR(pole.from[1], 11.0f, 1e-3f) << "through its middle across";
            EXPECT_NEAR(pole.from[2], 2.0f, 1e-3f);
            EXPECT_NEAR(pole.radius, 1.5f, 1e-3f) << "half its mean thickness, (2 + 4) / 4";
        } else {
            EXPECT_NEAR(length, 10.0f, 1e-3f) << "the post end to end";
            EXPECT_NEAR(pole.from[1], 0.0f, 1e-3f) << "an upright pole from the ground up";
            EXPECT_NEAR(pole.to[1], 10.0f, 1e-3f);
            EXPECT_NEAR(pole.radius, 1.0f, 1e-3f);
        }
    }
    ASSERT_EQ(visual.strips.size(), 1u);
    EXPECT_TRUE(visual.strips[0].stood_in) << "its parts stood in";
}

// A post turned about its own length is as thick whichever way it's turned: its width across taken along its own faces.
TEST(Crowns, APostIsAsThickTurnedAboutItself) {
    const auto post = [](float turn) {
        const float c = std::cos(turn), s = std::sin(turn);
        const auto at = [&](float x, float y, float z) { return std::array<float, 3>{c * x - s * z, y, s * x + c * z}; };
        std::vector<std::array<float, 3>> corners;
        // Its four sides, two triangles each, a box 2 by 10 by 2.
        const std::array<std::array<float, 2>, 4> square = {{{-1, -1}, {1, -1}, {1, 1}, {-1, 1}}};
        for (std::size_t k = 0; k < 4; k++) {
            const auto &a = square[k];
            const auto &b = square[(k + 1) % 4];
            corners.insert(corners.end(), {at(a[0], 0, a[1]), at(b[0], 0, b[1]), at(b[0], 10, b[1])});
            corners.insert(corners.end(), {at(a[0], 0, a[1]), at(b[0], 10, b[1]), at(a[0], 10, a[1])});
        }
        return dc::game::crowns::PoleOf(corners);
    };
    const auto square = post(0.0f);
    const auto turned = post(0.785398f);
    ASSERT_TRUE(square.has_value());
    ASSERT_TRUE(turned.has_value());
    EXPECT_NEAR(square->radius, 1.0f, 1e-3f);
    EXPECT_NEAR(turned->radius, 1.0f, 1e-3f) << "turned 45 degrees, no thicker";
}

// A fence drawn flat on a card: its rails along it at their shares across from the card's low u edge, its posts across it, upright, at
// their shares along.
TEST(Crowns, AFlatFencesCardIsMadePoles) {
    // A card 26 long along z, 10 tall, its u growing down it (as Norune's flat fences' cards are mapped): its low u edge at the top.
    dc::game::crowns::Card card{.from = {0.0f, 5.0f, 0.0f}, .to = {0.0f, 5.0f, 26.0f}, .across = {0.0f, -1.0f, 0.0f}, .width = 10.0f};
    const std::array<std::array<float, 2>, 1> rails = {{{0.25f, 0.05f}}};
    const std::array<std::array<float, 2>, 1> posts = {{{1.0f, 0.07f}}};
    const auto poles = dc::game::crowns::CardPoles(rails, posts, std::span(&card, 1));
    ASSERT_EQ(poles.size(), 2u);
    EXPECT_NEAR(poles[0].from[1], 7.5f, 1e-4f) << "a quarter of the way down from its low u edge, the top";
    EXPECT_NEAR(poles[0].to[2], 26.0f, 1e-4f) << "along the card";
    EXPECT_NEAR(poles[0].radius, 0.5f, 1e-4f);
    EXPECT_NEAR(poles[1].from[1], 0.0f, 1e-4f) << "a post from the card's lower side";
    EXPECT_NEAR(poles[1].to[1], 10.0f, 1e-4f);
    EXPECT_NEAR(poles[1].from[2], 26.0f, 1e-4f) << "at its end";
    EXPECT_NEAR(poles[1].radius, 0.7f, 1e-4f);

    // The next card of the fence, from where this one ends: one post where they meet, not two.
    dc::game::crowns::Card next{.from = {0.0f, 5.0f, 26.0f}, .to = {0.0f, 5.0f, 52.0f}, .across = {0.0f, -1.0f, 0.0f}, .width = 10.0f};
    const std::array<std::array<float, 2>, 2> both_ends = {{{0.0f, 0.07f}, {1.0f, 0.07f}}};
    const std::array<dc::game::crowns::Card, 2> fence = {card, next};
    EXPECT_EQ(dc::game::crowns::CardPoles({}, both_ends, fence).size(), 3u) << "three posts for two cards end to end";
}

// A rope railing drawn as a card of a hanging rope: a rope from the card's high v end's corners, sagging its share of the way down to its
// low v end's middle, in eight lengths.
TEST(Crowns, AHangingRopesCardIsMadeARope) {
    // A card 8 long along z, 6 tall, its v growing up it: its high v end at the top.
    dc::game::crowns::Card card{.from = {0.0f, 0.0f, 4.0f}, .to = {0.0f, 6.0f, 4.0f}, .across = {0.0f, 0.0f, 1.0f}, .width = 8.0f};
    const auto rope = dc::game::crowns::CardPoles({}, {}, std::span(&card, 1), std::array<float, 2>{0.5f, 0.05f});
    ASSERT_EQ(rope.size(), 8u);
    // Each length a radius (0.4) past where it meets the next, along itself.
    const auto back_off = [](const dc::game::crowns::Pole &pole, float t) {
        const std::array<float, 3> way = {pole.to[0] - pole.from[0], pole.to[1] - pole.from[1], pole.to[2] - pole.from[2]};
        const float length = std::hypot(way[0], way[1], way[2]);
        return std::array<float, 3>{pole.from[0] + way[0] * t / length, pole.from[1] + way[1] * t / length, pole.from[2] + way[2] * t / length};
    };
    const auto first = back_off(rope.front(), 0.4f);
    EXPECT_NEAR(first[2], 0.0f, 1e-4f) << "from one top corner";
    EXPECT_NEAR(first[1], 6.0f, 1e-4f);
    const auto &fourth = rope[3];
    const float fourth_length = std::hypot(fourth.to[0] - fourth.from[0], fourth.to[1] - fourth.from[1], fourth.to[2] - fourth.from[2]);
    const auto middle = back_off(fourth, fourth_length - 0.4f);
    EXPECT_NEAR(middle[1], 3.0f, 1e-4f) << "half way down at its middle";
    EXPECT_NEAR(middle[2], 4.0f, 1e-4f);
    EXPECT_NEAR(rope[0].radius, 0.4f, 1e-4f);
}

// A tapering trunk, a ring of eight sides narrowing from 2 at its foot to 1 at its top 12 up and leaning 3 along x, its bark's u 0 to 0.5
// round it and v 0.4 at its foot to 0.3 at its top: its rings follow its middle, as thick as it is at each height and as far along the
// bark, its v along it.
TEST(Crowns, ATrunksRingsFollowItsGirthAndBark) {
    std::vector<std::array<float, 3>> corners;
    std::vector<std::array<float, 2>> uvs;
    constexpr int kSides = 8;
    const auto at = [](int k, float t) {
        const float angle = 6.2831853f * static_cast<float>(k) / kSides;
        const float radius = 2.0f - t;
        return std::array<float, 3>{3.0f * t + radius * std::cos(angle), 12.0f * t, radius * std::sin(angle)};
    };
    for (int step = 0; step < 4; step++) {
        const float t0 = static_cast<float>(step) / 4.0f, t1 = static_cast<float>(step + 1) / 4.0f;
        for (int k = 0; k < kSides; k++) {
            const float u0 = 0.5f * static_cast<float>(k) / kSides, u1 = 0.5f * static_cast<float>(k + 1) / kSides;
            corners.insert(corners.end(), {at(k, t0), at(k + 1, t0), at(k + 1, t1), at(k, t0), at(k + 1, t1), at(k, t1)});
            uvs.insert(uvs.end(), {{u0, 0.4f - 0.1f * t0}, {u1, 0.4f - 0.1f * t0}, {u1, 0.4f - 0.1f * t1}, {u0, 0.4f - 0.1f * t0}, {u1, 0.4f - 0.1f * t1}, {u0, 0.4f - 0.1f * t1}});
        }
    }
    const auto trunk = dc::game::crowns::TrunkOf(corners, uvs);
    ASSERT_TRUE(trunk.has_value());
    ASSERT_GE(trunk->rings.size(), 3u);
    EXPECT_FALSE(trunk->along_u) << "its v follows it";
    const auto &foot = trunk->rings.front();
    const auto &top = trunk->rings.back();
    const bool upward = foot.at[1] < top.at[1];
    const auto &low = upward ? foot : top;
    const auto &high = upward ? top : foot;
    EXPECT_NEAR(low.at[0], 0.0f, 0.05f) << "its foot's middle";
    EXPECT_NEAR(high.at[0], 3.0f, 0.05f) << "leaning with it";
    EXPECT_NEAR(high.at[1], 12.0f, 0.05f);
    // An octagon's corners lie on its circle; the ring is their mean distance from its middle.
    EXPECT_NEAR(low.radius, 2.0f, 0.1f) << "as thick as its foot";
    EXPECT_NEAR(high.radius, 1.0f, 0.1f) << "narrowing to its top";
    EXPECT_NEAR(low.along, 0.4f, 1e-3f) << "as far along the bark";
    EXPECT_NEAR(high.along, 0.3f, 1e-3f);
    for (std::size_t r = 1; r < trunk->rings.size(); r++) {
        EXPECT_LT(std::abs(trunk->rings[r].radius - trunk->rings[r - 1].radius), 0.6f) << "no ring missing its girth";
    }
}

// The game's own trunks: five faces up it, its u along it, each face its v's whole span, one way then back, and darker at its foot.
TEST(Crowns, ATrunksBarkMayRunAlongItsU) {
    std::vector<std::array<float, 3>> corners;
    std::vector<std::array<float, 2>> uvs;
    std::vector<std::array<float, 4>> colours;
    constexpr int kSides = 5;
    const auto at = [](int k, float t) {
        const float angle = 6.2831853f * static_cast<float>(k) / kSides;
        return std::array<float, 3>{2.0f * std::cos(angle), 20.0f * t, 2.0f * std::sin(angle)};
    };
    const auto v = [](int k) { return k % 2 == 0 ? 0.36f : 0.46f; };
    for (int step = 0; step < 3; step++) {
        const float t0 = static_cast<float>(step) / 3.0f, t1 = static_cast<float>(step + 1) / 3.0f;
        for (int k = 0; k < kSides; k++) {
            corners.insert(corners.end(), {at(k, t0), at(k + 1, t0), at(k + 1, t1), at(k, t0), at(k + 1, t1), at(k, t1)});
            uvs.insert(uvs.end(), {{0.5f * t0, v(k)}, {0.5f * t0, v(k + 1)}, {0.5f * t1, v(k + 1)}, {0.5f * t0, v(k)}, {0.5f * t1, v(k + 1)}, {0.5f * t1, v(k)}});
            const std::array<float, 4> c0 = {0.5f + 0.5f * t0, 0.5f + 0.5f * t0, 0.5f + 0.5f * t0, 1.0f};
            const std::array<float, 4> c1 = {0.5f + 0.5f * t1, 0.5f + 0.5f * t1, 0.5f + 0.5f * t1, 1.0f};
            colours.insert(colours.end(), {c0, c0, c1, c0, c1, c1});
        }
    }
    const auto trunk = dc::game::crowns::TrunkOf(corners, uvs, colours);
    ASSERT_TRUE(trunk.has_value());
    EXPECT_TRUE(trunk->along_u) << "its u follows it";
    const auto &low = trunk->rings.front().at[1] < trunk->rings.back().at[1] ? trunk->rings.front() : trunk->rings.back();
    const auto &high = trunk->rings.front().at[1] < trunk->rings.back().at[1] ? trunk->rings.back() : trunk->rings.front();
    EXPECT_NEAR(low.along, 0.0f, 1e-3f);
    EXPECT_NEAR(high.along, 0.5f, 1e-3f);
    EXPECT_NEAR(low.colour[0], 0.5f, 1e-3f) << "shaded as the game shaded its foot";
    EXPECT_NEAR(high.colour[0], 1.0f, 1e-3f);
}

// A trunk's tube faces out (a one-sided bark drawn inward shows its far inside, lit from behind); its picture round it once and up it from
// its foot as far as each ring's place along the game's band, the band's top the picture's top.
TEST(Crowns, ATrunksTubeFacesOutWithItsPictureUpIt) {
    dc::game::crowns::TrunkShape trunk;
    trunk.rings = {{.at = {0.0f, 0.0f, 0.0f}, .radius = 2.0f, .along = 0.0f}, {.at = {0.0f, 10.0f, 0.0f}, .radius = 1.0f, .along = 0.25f}};
    trunk.along_u = true;
    const std::array<float, 4> band = {0.0f, 0.355f, 0.5f, 0.485f};
    const auto tube = dc::game::crowns::TrunkTubes(std::span(&trunk, 1), band);
    ASSERT_FALSE(tube.indices.empty());
    EXPECT_TRUE(tube.colours.empty()) << "a part the game lights as it draws is lit so";
    EXPECT_EQ(tube.positions.size(), 2u * 13u) << "twelve sides, and the seam's again";
    for (std::size_t i = 0; i + 2 < tube.indices.size(); i += 3) {
        const auto &a = tube.positions[tube.indices[i]];
        const auto &b = tube.positions[tube.indices[i + 1]];
        const auto &c = tube.positions[tube.indices[i + 2]];
        const std::array<float, 3> ab = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const std::array<float, 3> ac = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const std::array<float, 3> normal = {ab[1] * ac[2] - ab[2] * ac[1], ab[2] * ac[0] - ab[0] * ac[2], ab[0] * ac[1] - ab[1] * ac[0]};
        const std::array<float, 2> out = {(a[0] + b[0] + c[0]) / 3.0f, (a[2] + b[2] + c[2]) / 3.0f};
        EXPECT_GT(normal[0] * out[0] + normal[2] * out[1], 0.0f) << "triangle " << i / 3 << " faces out";
    }
    EXPECT_NEAR(tube.uvs[0][0], 0.0f, 1e-5f) << "round it once";
    EXPECT_NEAR(tube.uvs[12][0], 1.0f, 1e-5f);
    EXPECT_NEAR(tube.uvs[0][1], 0.0f, 1e-5f) << "its foot the picture's foot";
    EXPECT_NEAR(tube.uvs[13][1], 0.5f, 1e-5f) << "half way along the band, half way up the picture";

    // The band running down the trunk (its bark's along highest at its foot): the picture still from the foot up.
    trunk.rings[0].along = 0.5f;  // the foot, at the band's far end
    trunk.rings[1].along = 0.25f; // half way along it, down from there
    const auto down = dc::game::crowns::TrunkTubes(std::span(&trunk, 1), band);
    EXPECT_NEAR(down.uvs[0][1], 0.0f, 1e-5f) << "its foot the picture's foot";
    EXPECT_NEAR(down.uvs[13][1], 0.5f, 1e-5f) << "half way up, counted from the band's far end";
}

// A tiled bark (a "bark_tile" marker) laid at its real size: round the tube a whole number of times, as near the tile's side round its mean
// girth as can be, and up it by the way along it from its foot's height, whichever end its rings start at.
TEST(Crowns, ATiledBarkGoesRoundAWholeNumberOfTimesAndUpByLength) {
    dc::game::crowns::TrunkShape trunk;
    // From its top down: girth 2 pi 3 (about 18.8) at its foot, 2 pi 2 (12.6) at its top, a mean of about 15.7.
    trunk.rings = {{.at = {0.0f, 25.0f, 0.0f}, .radius = 2.0f}, {.at = {0.0f, 5.0f, 0.0f}, .radius = 3.0f}};
    const std::array<float, 4> band = {0.0f, 0.0f, 1.0f, 1.0f};
    const auto tube = dc::game::crowns::TrunkTubes(std::span(&trunk, 1), band, 5.0f);
    ASSERT_EQ(tube.uvs.size(), 2u * 13u);
    // Its rings from the foot up: the first ring of corners the foot's.
    EXPECT_NEAR(tube.positions[0][1], 5.0f, 1e-4f) << "laid from its foot";
    EXPECT_NEAR(tube.uvs[12][0], 3.0f, 1e-5f) << "round three times (15.7 over 5)";
    EXPECT_NEAR(tube.uvs[0][1], 1.0f, 1e-5f) << "its foot's height over the tile";
    EXPECT_NEAR(tube.uvs[13][1], 5.0f, 1e-5f) << "20 units on, four tiles more";
    // A thin one still goes round once.
    trunk.rings[0].radius = trunk.rings[1].radius = 0.1f;
    EXPECT_NEAR(dc::game::crowns::TrunkTubes(std::span(&trunk, 1), band, 5.0f).uvs[12][0], 1.0f, 1e-5f);
    // A picture twice as tall as it's wide (a "bark_tile_up" marker, a photograph's): as far round, half as many up.
    trunk.rings[0].radius = 2.0f;
    trunk.rings[1].radius = 3.0f;
    const auto tall = dc::game::crowns::TrunkTubes(std::span(&trunk, 1), band, 5.0f, 10.0f);
    EXPECT_NEAR(tall.uvs[12][0], 3.0f, 1e-5f) << "round as before";
    EXPECT_NEAR(tall.uvs[13][1], 2.5f, 1e-5f) << "25 units up over 10";
}

// A moss skirt: each tube from its foot up to the skirt's height above the tree's foot (the lowest ring of all), cut there, standing off the
// bark; its picture from 0 at the tree's foot to 1 at the skirt's top; a tube wholly above it none.
TEST(Crowns, AMossSkirtCoversTheTreesFootUpToItsHeight) {
    std::array<dc::game::crowns::TrunkShape, 2> trunks;
    trunks[0].rings = {{.at = {0.0f, 0.0f, 0.0f}, .radius = 2.0f}, {.at = {0.0f, 10.0f, 0.0f}, .radius = 1.0f}, {.at = {0.0f, 20.0f, 0.0f}, .radius = 1.0f}};
    trunks[1].rings = {{.at = {1.5f, 12.0f, 0.0f}, .radius = 1.0f}, {.at = {5.0f, 30.0f, 0.0f}, .radius = 1.0f}}; // a branch from the trunk above the skirt
    const dc::game::crowns::MossSkirt skirt{.height = 5.0f, .standoff = 0.1f, .material = 1};
    const auto shell = dc::game::crowns::TrunkMoss(trunks, skirt, 5.0f);
    ASSERT_EQ(shell.positions.size(), 2u * 13u) << "the trunk's foot ring and its cut at the top; the branch none";
    float highest = 0.0f;
    for (const auto &p : shell.positions) {
        highest = std::max(highest, p[1]);
    }
    EXPECT_NEAR(highest, 5.0f, 1e-4f) << "cut at the skirt's top";
    const float radius = std::hypot(shell.positions[0][0], shell.positions[0][2]);
    EXPECT_NEAR(radius, 2.1f, 1e-4f) << "standing off the bark";
    const float cut_radius = std::hypot(shell.positions[13][0], shell.positions[13][2]);
    EXPECT_NEAR(cut_radius, 1.6f, 1e-4f) << "as wide as the trunk half way between its rings, and the standoff";
    EXPECT_NEAR(shell.uvs[0][1], 0.0f, 1e-5f);
    EXPECT_NEAR(shell.uvs[13][1], 1.0f, 1e-5f);
    EXPECT_TRUE(dc::game::crowns::TrunkMoss(trunks, {.height = 0.0f}, 5.0f).positions.empty()) << "no height, no skirt";

    // A second tree in the piece standing higher (on a slope), far from the first: its own skirt from its own foot.
    std::array<dc::game::crowns::TrunkShape, 3> slope;
    slope[0] = trunks[0];
    slope[1] = trunks[1];
    slope[2].rings = {{.at = {40.0f, 12.0f, 0.0f}, .radius = 2.0f}, {.at = {40.0f, 30.0f, 0.0f}, .radius = 1.0f}};
    const auto both = dc::game::crowns::TrunkMoss(slope, skirt, 5.0f);
    ASSERT_EQ(both.positions.size(), 4u * 13u) << "each tree's foot ring and its cut; the branch still none";
    EXPECT_NEAR(both.positions[3u * 13u][1], 17.0f, 1e-4f) << "the higher tree's skirt cut 5 above its own foot";
    EXPECT_NEAR(both.uvs[2u * 13u][1], 0.0f, 1e-5f);

    // A stub drooping from the trunk: its lower end its tip, out from the trunk; its upper end against the trunk, so none.
    std::array<dc::game::crowns::TrunkShape, 2> droop;
    droop[0] = trunks[0];
    droop[1].rings = {{.at = {1.5f, 12.0f, 0.0f}, .radius = 0.5f}, {.at = {9.0f, 8.0f, 0.0f}, .radius = 0.5f}};
    EXPECT_EQ(dc::game::crowns::TrunkMoss(droop, {.height = 5.0f, .standoff = 0.1f}, 5.0f).positions.size(), 2u * 13u) << "the trunk's skirt only";
}

// Five-sided trunk faces up a part from y0 to y1 at x, u along it (0 to 0.5), v mirrored round it; its corners appended to the visual.
void TrunkPart(dc::render::Draw3DVisual &visual, float x, float radius, float y0, float y1, int steps) {
    const auto first = static_cast<std::uint32_t>(visual.vertices.size());
    constexpr int kSides = 5;
    for (int step = 0; step <= steps; step++) {
        for (int k = 0; k <= kSides; k++) {
            const float angle = 6.2831853f * static_cast<float>(k) / kSides;
            gfx::Vertex3D vertex{};
            vertex.position[0] = x + radius * std::cos(angle);
            vertex.position[1] = y0 + (y1 - y0) * static_cast<float>(step) / static_cast<float>(steps);
            vertex.position[2] = radius * std::sin(angle);
            vertex.uv[0] = 0.5f * static_cast<float>(step) / static_cast<float>(steps);
            vertex.uv[1] = k % 2 == 0 ? 0.36f : 0.46f;
            visual.vertices.push_back(vertex);
        }
    }
    for (std::uint32_t step = 0; step < static_cast<std::uint32_t>(steps); step++) {
        for (std::uint32_t k = 0; k < kSides; k++) {
            const std::uint32_t a = first + step * (kSides + 1) + k, b = a + 1, c = a + kSides + 1, d = c + 1;
            visual.indices.insert(visual.indices.end(), {a, b, d, a, d, c});
        }
    }
}

std::vector<Rule> TrunkRules() {
    std::vector<Rule> rules = kRules;
    Rule bark{.picture = "textures/other", .region = {0.0f, 0.0f, 1.0f, 1.0f}, .model = "trunk.gltf"};
    bark.trunk = true;
    rules.push_back(bark);
    return rules;
}

// A part of a trunk rule's plant that can't be read (a stub shorter than it's wide) stays as the game drew it; the plant's others are
// tubes.
TEST(Crowns, ATrunkPartNotReadStaysTheGames) {
    dc::render::Draw3DVisual visual;
    TrunkPart(visual, 0.0f, 2.0f, 0.0f, 21.0f, 3); // a trunk
    const auto stub_first = static_cast<std::uint32_t>(visual.indices.size());
    TrunkPart(visual, 0.0f, 3.0f, 30.0f, 31.0f, 1); // over it, apart, wider than it's long: its axis across it
    visual.strips = {Strip(7, 0, static_cast<std::uint32_t>(visual.indices.size()))};
    visual.strips[0].texture_name = "bark";
    const auto trees = SplitCards(visual, TrunkRules(), Picture);
    ASSERT_EQ(trees.size(), 1u);
    EXPECT_EQ(trees[0].trunks.size(), 1u) << "the trunk's tube only";
    std::uint32_t kept = 0, stood_in = 0;
    for (const auto &strip : visual.strips) {
        (strip.stood_in ? stood_in : kept) += strip.index_count;
    }
    EXPECT_EQ(kept, static_cast<std::uint32_t>(visual.indices.size()) - stub_first) << "the stub's triangles kept";
    EXPECT_EQ(stood_in, stub_first) << "the trunk's stood in";
}

// A part whose bark follows neither way along its axis isn't read as a trunk: a short, wide stub, its longest edge across it.
TEST(Crowns, ATrunkWhoseBarkDoesntFollowItIsLeft) {
    std::vector<std::array<float, 3>> corners;
    std::vector<std::array<float, 2>> uvs;
    constexpr int kSides = 5;
    const auto at = [](int k, float y) {
        const float angle = 6.2831853f * static_cast<float>(k) / kSides;
        return std::array<float, 3>{3.0f * std::cos(angle), y, 3.0f * std::sin(angle)};
    };
    for (int k = 0; k < kSides; k++) {
        corners.insert(corners.end(), {at(k, 0.0f), at(k + 1, 0.0f), at(k + 1, 1.0f), at(k, 0.0f), at(k + 1, 1.0f), at(k, 1.0f)});
        const float v0 = k % 2 == 0 ? 0.36f : 0.46f, v1 = k % 2 == 0 ? 0.46f : 0.36f;
        uvs.insert(uvs.end(), {{0.0f, v0}, {0.0f, v1}, {0.1f, v1}, {0.0f, v0}, {0.1f, v1}, {0.1f, v0}});
    }
    EXPECT_FALSE(dc::game::crowns::TrunkOf(corners, uvs).has_value());
}

// A rock made finer stays closed (each edge of its new surface shared by two triangles, no crack where its triangles meet), keeps its shape
// (its corners within a twentieth of its size of where they were) and its uvs, its normals of unit length.
TEST(Crowns, AFinerRockStaysClosedAndKeepsItsShape) {
    // A cube 10 a side, flat-shaded as the game's rocks (each face its own normals), two triangles a face, outward.
    dc::game::crowns::RockPart rock;
    const std::array<std::array<float, 3>, 8> corner = {{{0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0}, {0, 0, 10}, {10, 0, 10}, {10, 10, 10}, {0, 10, 10}}};
    const std::array<std::array<int, 4>, 6> faces = {{{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {2, 3, 7, 6}, {1, 2, 6, 5}, {0, 4, 7, 3}}};
    for (const auto &face : faces) {
        const auto &a = corner[face[0]], &b = corner[face[1]], &c = corner[face[2]];
        const std::array<float, 3> ab = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, ac = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        std::array<float, 3> n = {ab[1] * ac[2] - ab[2] * ac[1], ab[2] * ac[0] - ab[0] * ac[2], ab[0] * ac[1] - ab[1] * ac[0]};
        const float l = std::hypot(n[0], n[1], n[2]);
        n = {n[0] / l, n[1] / l, n[2] / l};
        // The first face wound the other way, as some of the game's rocks' triangles are, its normals still outward.
        const bool reversed = &face == &faces[0];
        for (const int k : reversed ? std::initializer_list<int>{0, 2, 1, 0, 3, 2} : std::initializer_list<int>{0, 1, 2, 0, 2, 3}) {
            rock.positions.push_back(corner[face[k]]);
            rock.normals.push_back(n);
            rock.uvs.push_back({0.1f + 0.3f * static_cast<float>(k % 2), 0.2f + 0.2f * static_cast<float>(k / 2)});
        }
    }
    const auto mesh = dc::game::crowns::RockMesh(std::span(&rock, 1), 2);
    EXPECT_EQ(mesh.indices.size() / 3, 12u * 16u) << "each triangle cut into sixteen";
    EXPECT_TRUE(mesh.colours.empty());
    const auto key = [](const std::array<float, 3> &p) { return std::array<long, 3>{std::lround(p[0] * 100), std::lround(p[1] * 100), std::lround(p[2] * 100)}; };
    std::map<std::array<long, 6>, int> edges;
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        for (int e = 0; e < 3; e++) {
            auto a = key(mesh.positions[mesh.indices[i + e]]), b = key(mesh.positions[mesh.indices[i + (e + 1) % 3]]);
            if (b < a) {
                std::swap(a, b);
            }
            edges[{a[0], a[1], a[2], b[0], b[1], b[2]}]++;
        }
    }
    for (const auto &[edge, count] : edges) {
        EXPECT_EQ(count, 2) << "every edge shared by two triangles";
    }
    for (const auto &c : corner) {
        float nearest = 1e9f;
        for (const auto &p : mesh.positions) {
            nearest = std::min(nearest, std::hypot(p[0] - c[0], p[1] - c[1], p[2] - c[2]));
        }
        EXPECT_LE(nearest, 10.0f / 14.0f + 1e-3f) << "a corner pushed no more than a fourteenth of its size";
    }
    for (std::size_t i = 0; i < mesh.positions.size(); i++) {
        EXPECT_NEAR(std::hypot(mesh.normals[i][0], mesh.normals[i][1], mesh.normals[i][2]), 1.0f, 1e-4f);
        EXPECT_GE(mesh.uvs[i][0], 0.1f - 1e-5f);
        EXPECT_LE(mesh.uvs[i][0], 0.4f + 1e-5f);
    }
    // Its faces kept: the cube's faces meet at 90 degrees, past the crease, so no normal leans half way between two of them (as one
    // smoothed across its edges would at the edge), only as far as its rugged surface tilts it.
    for (const auto &normal : mesh.normals) {
        EXPECT_GE(std::max({std::abs(normal[0]), std::abs(normal[1]), std::abs(normal[2])}), 0.8f) << "a face's normal, not an edge's mean";
    }
    // Every triangle facing out, from the cube's middle.
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const auto &a = mesh.positions[mesh.indices[i]], &b = mesh.positions[mesh.indices[i + 1]], &c = mesh.positions[mesh.indices[i + 2]];
        const std::array<float, 3> ab = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, ac = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const std::array<float, 3> n = {ab[1] * ac[2] - ab[2] * ac[1], ab[2] * ac[0] - ab[0] * ac[2], ab[0] * ac[1] - ab[1] * ac[0]};
        const std::array<float, 3> out = {(a[0] + b[0] + c[0]) / 3 - 5, (a[1] + b[1] + c[1]) / 3 - 5, (a[2] + b[2] + c[2]) / 3 - 5};
        EXPECT_GT(n[0] * out[0] + n[1] * out[1] + n[2] * out[2], 0.0f) << "triangle " << i / 3 << " faces out";
    }
    // Its own uvs: each face projected along the axis it faces, a picture's side to tile units.
    const auto own = dc::game::crowns::RockMesh(std::span(&rock, 1), 2, 20.0f);
    for (std::size_t i = 0; i < own.positions.size(); i++) {
        EXPECT_GE(own.uvs[i][0], -0.1f);
        EXPECT_LE(own.uvs[i][0], 0.6f) << "a cube 10 a side, half a picture across";
        EXPECT_GE(own.uvs[i][1], -0.1f);
        EXPECT_LE(own.uvs[i][1], 0.6f);
    }
}

// A bark rule's tube (the map's own trunk) made finer: its picture laid at its real size, round it a whole number of times so its seam
// meets, up it as long as it is; rounded between its flat sides and its circle; its moss a shell where the game's picture has it.
TEST(Crowns, ABarkTubeIsLaidAtItsRealSize) {
    // A tube of radius 5 and 40 high, eight sides and four rows, its picture round it once over u 0 to 0.5 and up it over v 0 to 1, as
    // the forest's trunks; its normals out.
    dc::game::crowns::RockPart tube;
    constexpr int kSides = 8, kRows = 4;
    const auto corner = [](int k, int row) {
        const float angle = 6.2831853f * static_cast<float>(k) / kSides;
        return std::array<float, 3>{5.0f * std::cos(angle), 10.0f * static_cast<float>(row), 5.0f * std::sin(angle)};
    };
    for (int row = 0; row < kRows; row++) {
        for (int k = 0; k < kSides; k++) {
            const std::array<std::pair<int, int>, 6> quad = {{{k, row}, {k, row + 1}, {k + 1, row + 1}, {k, row}, {k + 1, row + 1}, {k + 1, row}}};
            for (const auto &[kk, rr] : quad) {
                const auto p = corner(kk, rr);
                tube.positions.push_back(p);
                tube.normals.push_back({p[0] / 5.0f, 0.0f, p[2] / 5.0f});
                tube.uvs.push_back({0.5f * static_cast<float>(kk) / kSides, static_cast<float>(rr) / kRows});
            }
        }
    }
    const auto meshes = dc::game::crowns::BarkMesh(std::span(&tube, 1), 2, 10.0f);
    const auto &bark = meshes.bark;
    EXPECT_EQ(bark.indices.size() / 3, static_cast<std::size_t>(kSides * kRows * 2 * 16)) << "each triangle cut into sixteen";
    EXPECT_TRUE(meshes.moss.indices.empty()) << "no moss asked for";
    float low_u = 1e9f, high_u = -1e9f, low_v = 1e9f, high_v = -1e9f;
    for (std::size_t i = 0; i < bark.positions.size(); i++) {
        const auto &p = bark.positions[i];
        const float radius = std::hypot(p[0], p[2]);
        EXPECT_GE(radius, 5.0f * std::cos(3.14159265f / kSides) - 1e-3f) << "no further in than its flat sides";
        EXPECT_LE(radius, 5.05f) << "no further out than its circle";
        low_u = std::min(low_u, bark.uvs[i][0]);
        high_u = std::max(high_u, bark.uvs[i][0]);
        low_v = std::min(low_v, bark.uvs[i][1]);
        high_v = std::max(high_v, bark.uvs[i][1]);
        // Up it at its real size: 40 high, four tiles.
        EXPECT_NEAR(bark.uvs[i][1], p[1] / 10.0f, 0.02f);
    }
    // Round it some 30.6 units (its eight sides' chords): three tiles, a whole number, so the seam meets.
    EXPECT_NEAR(low_u, 0.0f, 1e-4f);
    EXPECT_NEAR(high_u, 3.0f, 1e-4f);
    EXPECT_NEAR(low_v, 0.0f, 1e-4f);
    EXPECT_NEAR(high_v, 4.0f, 1e-3f);
    // Moss in a band from its foot (thick at v 0, its picture's top at v 0.5): a shell over the lower part, standing off the bark, across it
    // from 0 at the foot, round it as the bark is.
    const auto band = dc::game::crowns::BarkMesh(std::span(&tube, 1), 2, 10.0f, dc::game::crowns::MossPlace{.way_u = false, .thick = 0.0f, .edge = 0.5f}, 0.2f);
    ASSERT_FALSE(band.moss.indices.empty());
    for (std::size_t i = 0; i < band.moss.positions.size(); i++) {
        const auto &p = band.moss.positions[i];
        EXPECT_LE(p[1], 0.85f * 20.0f + 2.5f + 1e-3f) << "none past where its picture runs out, a finer row's slack";
        EXPECT_GE(std::hypot(p[0], p[2]), 5.0f * std::cos(3.14159265f / kSides) + 0.19f) << "off the bark";
        EXPECT_GE(band.moss.uvs[i][1], 0.0f);
        EXPECT_LE(band.moss.uvs[i][1], 0.95f + 1e-5f) << "held below its picture's top";
        EXPECT_NEAR(band.moss.uvs[i][1], std::min(p[1] / 20.0f, 0.95f), 0.02f);
    }
    // A strip down one side (u 0.25 the far side, x -5): only there.
    const auto strip = dc::game::crowns::BarkMesh(std::span(&tube, 1), 2, 10.0f, dc::game::crowns::MossPlace{.way_u = true, .thick = 0.25f, .edge = 0.35f}, 0.2f);
    ASSERT_FALSE(strip.moss.indices.empty());
    for (const auto &p : strip.moss.positions) {
        EXPECT_LT(p[0], 0.0f) << "on the side its picture's strip lies";
    }
}

// An overgrown rule's sign: moss over its board from its top down, as far as its picture's moss reaches, standing off each face the way it
// faces; nothing for a part that shows a strip of its region only (a torch's straps).
TEST(Crowns, ASignIsOvergrownFromItsTop) {
    // A box board 24 long along x, 8 high (y 10 to 18), 1 thick, two triangles a face wound out, its front showing the region whole.
    dc::game::crowns::RockPart board;
    const std::array<std::array<float, 3>, 8> corner = {{{0, 10, 0}, {24, 10, 0}, {24, 18, 0}, {0, 18, 0}, {0, 10, 1}, {24, 10, 1}, {24, 18, 1}, {0, 18, 1}}};
    const std::array<std::array<int, 4>, 6> faces = {{{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {2, 3, 7, 6}, {1, 2, 6, 5}, {0, 4, 7, 3}}};
    for (const auto &face : faces) {
        const auto &a = corner[face[0]], &b = corner[face[1]], &c = corner[face[2]];
        const std::array<float, 3> ab = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, ac = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        std::array<float, 3> n = {ab[1] * ac[2] - ab[2] * ac[1], ab[2] * ac[0] - ab[0] * ac[2], ab[0] * ac[1] - ab[1] * ac[0]};
        const float l = std::hypot(n[0], n[1], n[2]);
        n = {n[0] / l, n[1] / l, n[2] / l};
        for (const int k : {0, 1, 2, 0, 2, 3}) {
            board.positions.push_back(corner[face[k]]);
            board.normals.push_back(n);
            board.uvs.push_back({k == 1 || k == 2 ? 0.4f : 0.2f, k >= 2 ? 0.9f : 0.6f});
        }
    }
    const std::array<float, 4> region = {0.2f, 0.6f, 0.4f, 0.9f};
    const auto mesh = dc::game::crowns::OvergrownMoss(std::span(&board, 1), region, 2.5f, 0.05f);
    ASSERT_FALSE(mesh.indices.empty());
    EXPECT_TRUE(mesh.colours.empty()) << "the board unshaded";
    for (std::size_t i = 0; i < mesh.positions.size(); i++) {
        const auto &p = mesh.positions[i];
        EXPECT_GE(p[1], 18.0f - 0.85f * 2.5f - 1e-3f) << "no further down than its picture's moss reaches";
        EXPECT_LE(p[1], 18.05f + 1e-3f);
        EXPECT_GE(mesh.uvs[i][1], -1e-4f);
        EXPECT_LE(mesh.uvs[i][1], 0.85f + 1e-4f);
        // Off the board, out the way its face does.
        const auto &n = mesh.normals[i];
        EXPECT_NEAR(std::hypot(n[0], n[1], n[2]), 1.0f, 1e-4f);
        const bool outside = p[0] < -0.04f || p[0] > 24.04f || p[2] < -0.04f || p[2] > 1.04f || p[1] > 18.04f;
        EXPECT_TRUE(outside) << "standing off the wood";
        EXPECT_GT(n[1], -0.7f) << "no moss under the board";
        // Down it from 0 at its top, the picture's side 2.5 units.
        if (std::abs(n[1]) < 0.5f) {
            EXPECT_NEAR(mesh.uvs[i][1], (18.0f - p[1]) / 2.5f, 1e-3f);
        }
    }
    // Each triangle facing out, from the board's middle.
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const auto &a = mesh.positions[mesh.indices[i]], &b = mesh.positions[mesh.indices[i + 1]], &c = mesh.positions[mesh.indices[i + 2]];
        const std::array<float, 3> ab = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, ac = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const std::array<float, 3> n = {ab[1] * ac[2] - ab[2] * ac[1], ab[2] * ac[0] - ab[0] * ac[2], ab[0] * ac[1] - ab[1] * ac[0]};
        const std::array<float, 3> out = {(a[0] + b[0] + c[0]) / 3 - 12, (a[1] + b[1] + c[1]) / 3 - 14, (a[2] + b[2] + c[2]) / 3 - 0.5f};
        EXPECT_GT(n[0] * out[0] + n[1] * out[1] + n[2] * out[2], 0.0f) << "triangle " << i / 3 << " faces out";
    }
    // A strip of its region only (a torch's straps): none.
    dc::game::crowns::RockPart strap = board;
    for (auto &uv : strap.uvs) {
        uv[1] = 0.7f + 0.03f * uv[1];
    }
    EXPECT_TRUE(dc::game::crowns::OvergrownMoss(std::span(&strap, 1), region, 2.5f, 0.05f).indices.empty());
}

// A mat rule's card as moss in its place: down it as the game's picture runs (thick at the region's highest v), cut where the moss runs
// out, whichever way the card lies, standing off it.
TEST(Crowns, AMatCardIsMossAsItsPictureRuns) {
    // A card lying almost flat (a roof's slope), 10 by 10, its v 0.75 at its far edge (z 10) and 0.25 at its near one.
    dc::game::crowns::RockPart card;
    const std::array<std::array<float, 3>, 4> corner = {{{0, 0, 0}, {10, 0, 0}, {10, 1, 10}, {0, 1, 10}}};
    const std::array<std::array<float, 2>, 4> uv = {{{0.0f, 0.25f}, {0.5f, 0.25f}, {0.5f, 0.75f}, {0.0f, 0.75f}}};
    for (const int k : {0, 2, 1, 0, 3, 2}) {
        card.positions.push_back(corner[k]);
        card.normals.push_back({0.0f, 1.0f, 0.0f});
        card.uvs.push_back(uv[k]);
    }
    const auto mesh = dc::game::crowns::MatMoss(card, 0.05f);
    ASSERT_FALSE(mesh.indices.empty()) << "a flat card still mossed";
    for (std::size_t i = 0; i < mesh.positions.size(); i++) {
        EXPECT_GE(mesh.uvs[i][1], -1e-4f);
        EXPECT_LE(mesh.uvs[i][1], 0.85f + 1e-4f);
        // Down it from its higher edge (z 10, v 0.75): 0 there, the moss running out by z 1.5.
        EXPECT_NEAR(mesh.uvs[i][1], (10.0f - (mesh.positions[i][2])) / 10.0f, 0.02f);
        EXPECT_GT(std::abs(mesh.normals[i][1]), 0.9f) << "facing up or down, each face its own side";
    }
    // Each triangle wound the way its normals face, off its own side of the card.
    int up = 0, down = 0;
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const auto &a = mesh.positions[mesh.indices[i]], &b = mesh.positions[mesh.indices[i + 1]], &c = mesh.positions[mesh.indices[i + 2]];
        const float ny = (b[2] - a[2]) * (c[0] - a[0]) - (b[0] - a[0]) * (c[2] - a[2]);
        EXPECT_GT(ny * mesh.normals[mesh.indices[i]][1], 0.0f) << "triangle " << i / 3 << " wound as its normal faces";
        const float y = (a[1] + b[1] + c[1]) / 3.0f, card = 0.1f * ((a[2] + b[2] + c[2]) / 3.0f);
        (y > card ? up : down)++;
    }
    EXPECT_EQ(up, down) << "as many above the card as below it";
    // The same card laid the other way up (its v 0.75 at its lower edge): still thick at its higher edge.
    dc::game::crowns::RockPart turned = card;
    for (auto &uv : turned.uvs) {
        uv[1] = 1.0f - uv[1];
    }
    const auto other = dc::game::crowns::MatMoss(turned, 0.05f);
    ASSERT_FALSE(other.indices.empty());
    for (std::size_t i = 0; i < other.positions.size(); i++) {
        EXPECT_NEAR(other.uvs[i][1], (10.0f - other.positions[i][2]) / 10.0f, 0.02f) << "thick at its higher edge whichever way its picture runs";
    }
    // A fringe's (from_high_v): thick at its picture's highest v whichever end lies higher, the turned card's lower edge (z 0).
    const auto fringe = dc::game::crowns::MatMoss(turned, 0.05f, true);
    ASSERT_FALSE(fringe.indices.empty());
    for (std::size_t i = 0; i < fringe.positions.size(); i++) {
        EXPECT_NEAR(fringe.uvs[i][1], fringe.positions[i][2] / 10.0f, 0.02f) << "thick at its picture's dense edge";
    }
}

// A trunk parting into two branches forks where it parts: one ring across it below, two above; a trunk that doesn't fork, never.
TEST(Crowns, ATrunkForksWhereItPartsIntoBranches) {
    std::vector<std::array<float, 3>> corners;
    const auto prism = [&](float x, float radius, float y0, float y1) {
        constexpr int kSides = 5;
        for (int k = 0; k < kSides; k++) {
            const float a0 = 6.2831853f * static_cast<float>(k) / kSides, a1 = 6.2831853f * static_cast<float>(k + 1) / kSides;
            const std::array<float, 3> p00 = {x + radius * std::cos(a0), y0, radius * std::sin(a0)}, p10 = {x + radius * std::cos(a1), y0, radius * std::sin(a1)};
            const std::array<float, 3> p01 = {x + radius * std::cos(a0), y1, radius * std::sin(a0)}, p11 = {x + radius * std::cos(a1), y1, radius * std::sin(a1)};
            corners.insert(corners.end(), {p00, p10, p11, p00, p11, p01});
        }
    };
    prism(0.0f, 2.0f, 0.0f, 10.0f);
    EXPECT_FALSE(std::isfinite(dc::game::crowns::ForkHeight(corners))) << "one trunk, no fork";
    prism(-3.0f, 1.0f, 10.0f, 20.0f);
    prism(3.0f, 1.0f, 10.0f, 20.0f);
    const float fork = dc::game::crowns::ForkHeight(corners);
    EXPECT_GT(fork, 9.0f);
    EXPECT_LE(fork, 10.0f + 1e-4f) << "just under where the branches leave it";
    // As tubes from cuts across it: the trunk's up to the fork, and a branch's each side from there to the top, each as wide as it is.
    std::vector<std::array<float, 2>> uvs(corners.size());
    for (std::size_t i = 0; i < corners.size(); i++) {
        uvs[i] = {0.1f, corners[i][1] / 40.0f};
    }
    const auto tubes = dc::game::crowns::TrunkBranches(corners, uvs, {});
    ASSERT_EQ(tubes.size(), 3u) << "the trunk and two branches";
    EXPECT_FALSE(tubes[0].along_u) << "its v follows it";
    for (const auto &ring : tubes[0].rings) {
        EXPECT_NEAR(ring.at[0], 0.0f, 0.3f);
        EXPECT_NEAR(ring.radius, 1.85f, 0.25f) << "as wide as the trunk";
    }
    EXPECT_LT(tubes[0].rings.front().at[1], 0.0f) << "stood on the ground, a little under the part's lowest corner";
    // A trunk leaning 4 along x over its 10 stands upright under its top, its lowest part curving back over where its foot stood, as
    // wide as it was there (a foot widened round the top's place to cover it stood out through the plants about it).
    std::vector<std::array<float, 3>> leaning;
    std::vector<std::array<float, 2>> leaning_uvs;
    for (std::size_t i = 0; i < corners.size(); i++) {
        auto p = corners[i];
        if (p[1] <= 10.0f) {
            p[0] += 4.0f * (1.0f - p[1] / 10.0f);
        }
        leaning.push_back(p);
        leaning_uvs.push_back(uvs[i]);
    }
    const auto upright = dc::game::crowns::TrunkBranches(leaning, leaning_uvs, {});
    ASSERT_FALSE(upright.empty());
    const auto &stood = upright[0].rings;
    const float foot = stood[1].at[1], span = stood.back().at[1] - foot;
    for (const auto &ring : stood) {
        if (ring.at[1] - foot >= 0.35f * span) {
            EXPECT_NEAR(ring.at[0], stood.back().at[0], 1e-4f) << "upright above its foot";
        }
        EXPECT_NEAR(ring.radius, 1.85f, 0.25f) << "as wide as the game's, its foot no wider";
    }
    EXPECT_NEAR(stood.front().at[0], 4.0f, 0.4f) << "its foot where the game's stood";
    EXPECT_NEAR(stood[1].at[0], stood.front().at[0], 1e-4f) << "the ring under it straight below its foot";
    EXPECT_LT(stood.front().at[1], 0.0f) << "on the ground";
    for (std::size_t b = 1; b < 3; b++) {
        EXPECT_LT(tubes[b].rings.front().at[1], 10.0f) << "a branch from the trunk's ring it parts from";
        EXPECT_NEAR(std::abs(tubes[b].rings.back().at[0]), 3.0f, 0.3f) << "up its own branch";
        EXPECT_NEAR(tubes[b].rings.back().radius, 0.93f, 0.15f);
        EXPECT_GT(tubes[b].rings.back().at[1], 19.0f);
    }
}

TEST(Crowns, APoleNeedsALength) {
    const std::array<std::array<float, 3>, 3> point = {{{1.0f, 2.0f, 3.0f}, {1.0f, 2.0f, 3.0f}, {1.0f, 2.0f, 3.0f}}};
    EXPECT_FALSE(dc::game::crowns::PoleOf(point).has_value());
    const std::array<std::array<float, 3>, 1> one = {{{0.0f, 0.0f, 0.0f}}};
    EXPECT_FALSE(dc::game::crowns::PoleOf(one).has_value());
}

} // namespace
