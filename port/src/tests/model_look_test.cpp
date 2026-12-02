// A glTF material's look (data/model_meshes.hpp): standard glTF for a pack's model, the game's codes for the game's own.

#include <gtest/gtest.h>

#include "data/model_meshes.hpp"

namespace dc::test {

namespace {

using data::model_meshes::AlphaMode;
using data::model_meshes::CodedLook;
using data::model_meshes::Look;
using data::model_meshes::StandardLook;

TEST(ModelLook, StandardGltfSaysAPacksModel) {
    Look look = StandardLook(AlphaMode::Opaque, 0.5f, true, false, false);
    EXPECT_EQ(look.blend, Look::Blend::Opaque);
    EXPECT_EQ(look.alpha_ref, -1);
    EXPECT_FALSE(look.cull);
    EXPECT_FALSE(look.coded);

    // Cut at the cut-off, the game's 0x80 opaque, and solid where it isn't cut.
    look = StandardLook(AlphaMode::Mask, 0.5f, false, false, false);
    EXPECT_EQ(look.blend, Look::Blend::Opaque);
    EXPECT_EQ(look.alpha_ref, 64);
    EXPECT_TRUE(look.cull);

    look = StandardLook(AlphaMode::Blend, 0.5f, true, true, true);
    EXPECT_EQ(look.blend, Look::Blend::Alpha);
    EXPECT_TRUE(look.self_lit);
    EXPECT_TRUE(look.light);
}

TEST(ModelLook, TheGamesCodesSayItsOwn) {
    const Look standard = StandardLook(AlphaMode::Mask, 0.5f, true, false, false);
    // Everything the game draws blends, testing too where the frame asks.
    Look look = CodedLook(standard, "a7f");
    EXPECT_EQ(look.blend, Look::Blend::Alpha);
    EXPECT_EQ(look.alpha_ref, 0x7F);
    look = CodedLook(standard, "CFSzo");
    EXPECT_TRUE(look.self_lit);
    EXPECT_TRUE(look.cull);
    EXPECT_FALSE(look.depth_write);
    EXPECT_TRUE(look.ignore_depth);
    EXPECT_EQ(look.alpha_ref, -1);
    EXPECT_EQ(CodedLook(standard, "APP").blend, Look::Blend::Add);
    EXPECT_EQ(CodedLook(standard, "ann").blend, Look::Blend::Subtract);
    EXPECT_TRUE(CodedLook(standard, "ct").boosted);
}

} // namespace

} // namespace dc::test
