#pragma once

#include <vector>

#include "common.h"

namespace dc::game {

struct WEAPON_HAVE;

/**
 * Describes one destination displayed by the weapon build-up menu.
 */
struct WEP_BUILDUP_INFO {
    s16 weapon_no; /**< Destination weapon identifier. */
    s16 enabled;   /**< Whether the held weapon meets this destination's requirements. */
};

STATIC_ASSERT(sizeof(WEP_BUILDUP_INFO) == 4);

/**
 * Tests whether a weapon has no further build-up destination.
 */
int IsLastWeapon(int weapon_no);

/**
 * Tests whether a weapon builds up into nothing in the chart (item::BuildUpLinks).
 */
int IsNotBuildUpWeapon(int weapon_no);

/**
 * Replaces a held weapon's values with those of its build-up destination.
 */
void SetWeaponBuildValue(WEAPON_HAVE *weapon, int destination_no);

/**
 * Every weapon a held weapon builds up into, in the chart's order (item::BuildUpLinks), each enabled when the held
 * weapon meets what that link needs; empty for no weapon. Retail's EnableBuildUpModel and its Mardan special case, as
 * many targets as the chart holds.
 */
std::vector<WEP_BUILDUP_INFO> BuildUpChoices(WEAPON_HAVE *weapon);

} // namespace dc::game
