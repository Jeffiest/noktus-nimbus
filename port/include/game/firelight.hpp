#pragma once

#include <array>
#include <cstdint>

namespace dc::game {

class CTexture;

struct EDIT_EFFECT_INFO;

/**
 * @file
 * Fires as point lights, with modern light (step 7's point lights): the town's and the dungeons' fires lighting what's around them as light does.
 */

/**
 * Gives a fire's light for this tick, flickering gently as a fire does, where its flame burns; nothing without modern light. The game's average fire
 * brightness at fifteen units: nearer it's brighter, further fainter, as light falls off, and none past eighty units.
 * @param key Who the fire is from tick to tick, never 0: its flicker and its place between ticks follow it.
 * @param flame Where the flame burns, in the world.
 */
void GiveFireLight(std::uint64_t key, const float *flame);

/**
 * A dungeon's torch's light: as GiveFireLight, at a share of a town's, its torches hanging close to what they light.
 */
void GiveDungeonFireLight(std::uint64_t key, const float *flame);

/**
 * Gives a candle's light for this tick, as GiveFireLight does a fire's: a small flame, a share of a torch's light reaching less far.
 * @param key Who the candle is from tick to tick, never 0.
 * @param flame Where its flame burns, in the world.
 */
void GiveCandleLight(std::uint64_t key, const float *flame);

/**
 * Gives the light of an effect the game draws as a flame (EDIT_EFFECT_INFO), a fire or a lit candle, where it burns; nothing for other effects. The
 * effect's frame must stand where the game draws it from.
 */
void GiveEffectLight(const EDIT_EFFECT_INFO *effect);

/**
 * Gives one of the opening's fires as a light, as it's drawn this tick. Only a fire drawn whole (its flag 1) gives one: the lamps drawn as a halo alone
 * glow the magic's purple, which a flame's warm light would fight, and a fire the game has hidden far underground gives none.
 * @param index Its place in OP_FirePosition, which keys it.
 * @param pos Where it stands, as CFireOmni::pos holds it.
 * @param fire_flag Its OP_FireFlg.
 */
void GiveOpeningFireLight(int index, const float *pos, int fire_flag);

/**
 * Whether a fire's shimmer would have been laid back on the screen since this was last asked: CFireOmni::DrawRaster, where the renderer draws the heat
 * itself (render::ModernHeat) and the game's copy isn't laid back. Asking clears it.
 */
bool TakeShimmerShown();

/**
 * While one stands, CFireOmni::DrawFire's halo (its second layer, the large flickering sprite) is a glow where the renderer draws them
 * (render::ModernGlow): its heart past white, which bloom spreads, the light it threw on what's around being the fire's point light. Stood around the
 * fires that give their light (GiveFireLight and the like), so a halo with no light behind it (the opening's purple lamps) stays as drawn.
 */
class HaloAsGlow {
public:
    /** @param dungeon A dungeon's fires: their glows at the share of a town's that their light is (GiveDungeonFireLight). */
    explicit HaloAsGlow(bool dungeon = false);
    ~HaloAsGlow();
    HaloAsGlow(const HaloAsGlow &) = delete;
    HaloAsGlow &operator=(const HaloAsGlow &) = delete;

private:
    bool previous_dungeon_;
};

/**
 * Gives a fire's halo as a glow, in place of drawing it, if one stands (HaloAsGlow) and the renderer can (render::AddGlow): false for the caller to
 * draw the game's.
 * @param middle Where the halo's middle is, in the world.
 * @param scale The halo's scale, as DrawFire was given it.
 * @param flicker How wide the halo flickers this tick, 1 to 1.1.
 * @param seen_through How far towards the eye the game drew its halo in front of the flame, so its lamp's glass and the flame's body didn't hide it.
 * @param open_flame Whether the game draws the flame's own core with the halo, a torch's open fire: its glow is yellower than a lamp's, whose halo
 *                   alone shows its flame through its glass.
 */
bool GiveHaloGlow(const float *middle, float scale, float flicker, float seen_through, bool open_flame);

/**
 * Gives a fire's flame to the renderer, where it draws them (render::ModernFire), in place of CFireOmni::DrawFire's core sprites: false for the caller
 * to draw the game's.
 * @param middle Where the game centres its flame's sprites, in the world.
 * @param scale The fire's scale, as DrawFire was given it.
 * @param fog How much of it the fog leaves, 0 to 1, as the game's sprites were fogged.
 * @param glows Whether it glows from its own shape, for bloom to spread, in place of the game's halo round it (HaloGlowWanted).
 */
bool GiveFlame(const float *middle, float scale, float fog, bool glows = false);

/**
 * Gives the flame of a lamp the game shows by its halo alone (a two-layer fire drawing only its halo), where the renderer draws flames and a halo would
 * be a glow (HaloGlowWanted): the renderer's flame inside it, glowing from itself, seen through its glass as the halo was. False for the caller to
 * give the halo (GiveHaloGlow) or draw the game's.
 * @param middle The halo's middle, in the world.
 * @param scale The halo's scale, as DrawFire was given it.
 * @param fog How much of it the fog leaves, 0 to 1.
 * @param seen_through How far towards the eye the game drew its halo in front of the flame; the flame is seen through no more than its own
 *        width of what stands there (its lamp's glass).
 */
bool GiveLampFlame(const float *middle, float scale, float fog, float seen_through);

/**
 * Gives a candle's flame to the renderer, where it draws flames (render::ModernFire), in place of CCandleEffect's sprite, glowing from itself where
 * the renderer draws glows: false for the caller to draw the game's.
 * @param position The candle's place, as CCandleEffect has it.
 * @param half_width, half_height The sprite's, as CCandleEffect has them (its width, and twice its height).
 */
bool GiveCandleFlame(const float *position, float half_width, float half_height);

/** While one stands, CFireOmni::DrawFire's flame burns down in a cup (noktus::Fire::cupped), whose near side hides the flame's foot seen from
 *  below: a town's fires (the game's are all Norune's, its sconces' bowls and its cave's pillar tops). Without, its body wraps what's at its foot
 *  (a dungeon's torch heads). */
class FlameInCup {
public:
    FlameInCup();
    ~FlameInCup();
    FlameInCup(const FlameInCup &) = delete;
    FlameInCup &operator=(const FlameInCup &) = delete;
};

/** While one stands, spared (its flame given, glowing from itself), a fire's halo isn't given as a glow (GiveHaloGlow says it was), nor drawn. */
class HaloSpared {
public:
    explicit HaloSpared(bool spared);
    ~HaloSpared();
    HaloSpared(const HaloSpared &) = delete;
    HaloSpared &operator=(const HaloSpared &) = delete;

private:
    bool spared_;
};

/** Whether a fire's halo is given as light where it's drawn (a HaloAsGlow stands, with the renderer's glows): a fire whose flame is given
 *  (GiveFlame) then glows from the flame itself, its halo left out. */
bool HaloGlowWanted();

/** While one stands, the flames given (GiveFlame) are this fire's, from tick to tick: a town's effect, which may stand on a part that moves. Without
 * one, a flame is known by where it burns (a dungeon's fires, one object moved from fire to fire). */
class FlameKey {
public:
    explicit FlameKey(std::uint64_t key);
    ~FlameKey();
    FlameKey(const FlameKey &) = delete;
    FlameKey &operator=(const FlameKey &) = delete;

private:
    std::uint64_t previous_;
};

/** While one stands, the flames given (GiveFlame, GiveLampFlame, GiveCandleFlame) and the glows given for halos (GiveHaloGlow) take their colour
 *  from the game's art for the fire, the texture its sprites add: one of another colour than fire's (the opening's lavender torches) burns in it
 *  (noktus::Fire::hue), and one of fire's colours keeps the renderer's own. */
class FlameArt {
public:
    explicit FlameArt(const CTexture *texture);
    ~FlameArt();
    FlameArt(const FlameArt &) = delete;
    FlameArt &operator=(const FlameArt &) = delete;

private:
    std::array<float, 3> previous_;
};

/** A fire's hue from the texture its sprites add (render::PortTextureGlow), in linear light and its brightest channel 1: nothing (all 0) where it's
 *  fire's colour (red the brightest, then green, blue the least, give or take, or near white) or gives no light. */
std::array<float, 3> FireHue(const std::array<float, 3> &glow);

/** How far above where a fire stands its flame burns, as CFireOmni draws it. */
inline constexpr float kFlameRise = 4.6f;

} // namespace dc::game
