#pragma once

#include <array>
#include <optional>
#include <vector>

/**
 * The weapons' build-up chart (docs/ITEM_FRAMEWORK.md, "Build-up"): links, each a weapon that builds up into another with
 * what it needs. Vanilla's come from the weapon table's masks as the documents leave them; every pack adds, changes and
 * removes links with gameplay/items/buildup.patch.json, so packs adding weapons that build from or into the same weapon
 * all keep theirs.
 */
namespace dc::item {

/**
 * What a held weapon needs to be built up into a link's target. A stated value is a minimum, a negative one a maximum
 * of its size, as retail's are; an unstated one is the target's own value when `from_target`, else not needed.
 */
struct BuildUpNeeds {
    std::optional<int>                 attack;
    std::optional<int>                 magic;
    std::array<std::optional<int>, 5>  elements; /**< Fire, ice, thunder, wind, holy. */
    std::array<std::optional<int>, 10> families; /**< Dragon, undead, marine, rock, plant, beast, sky, metal, mimic, mage. */
    std::optional<int>                 mardan_caught; /**< Mardan Garayan caught: retail's count, cleared when Mardan Eins or Twei builds up. */
    bool                               from_target = true;

    bool operator==(const BuildUpNeeds &) const = default;
};

/**
 * One weapon a weapon builds up into.
 */
struct BuildUpLink {
    int          into = -1; /**< The target's number. */
    BuildUpNeeds needs;
};

/**
 * Builds the chart from the weapon table and every pack's patch, reporting the links left out and the ones a pack
 * changed over another's. Called by Load once the items are registered.
 */
void LoadBuildUp();

/**
 * The weapons a weapon builds up into, in the chart's order (vanilla's by their place in the owner's run, then packs'
 * in load order); empty for none.
 */
const std::vector<BuildUpLink> &BuildUpLinks(int from);

} // namespace dc::item
