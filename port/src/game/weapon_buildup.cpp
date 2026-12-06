#include "weapon_buildup.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <vector>

#include "battlemenu.hpp"
#include "item/buildup.hpp"
#include "itemdata.hpp"
#include "menu_draw.hpp"
#include "menu_dungeon.hpp"
#include "menu_inventory.hpp"
#include "menu_save.hpp"
#include "shop.hpp"

namespace dc::game {

namespace {

// A non-negative requirement is a minimum; a negative one is a maximum of its magnitude.
int BuildMenuCompVolume(char requirement, char value) {
    if (requirement >= 0) {
        return value >= requirement ? 1 : 0;
    }

    requirement = static_cast<char>(-requirement);
    return requirement < value ? 0 : 1;
}

int BuildMenuCompVolume(short requirement, short value) {
    if (requirement >= 0) {
        return value >= requirement ? 1 : 0;
    }

    requirement = static_cast<short>(-requirement);
    return requirement < value ? 0 : 1;
}

constexpr std::array<s16, 15> kLastWeapons = {
    ITEM_WEAPON_ARISE_MARDAN,
    ITEM_WEAPON_7THHEAVEN,
    ITEM_WEAPON_SWORD_OF_ZEUS,
    ITEM_WEAPON_CHRONICLE_SWORD,
    ITEM_WEAPON_SUPER_STEVE,
    ITEM_WEAPON_ANGE_GEAR,
    ITEM_WEAPON_TALL_HAMMER,
    ITEM_WEAPON_INFERNO,
    ITEM_WEAPON_MOBIUS_RING,
    ITEM_WEAPON_SECRET_ARMLET,
    ITEM_WEAPON_HERCULES_WRATH,
    ITEM_WEAPON_BABEL_S_SPEAR,
    ITEM_WEAPON_STAR_BREAKER,
    ITEM_WEAPON_SUPERNOVA,
    -1,
};

// Whether a held weapon meets a link's needs: each stated one, and each unstated one as the target's own value where the
// link takes them from it, compared as retail's CompareBuildUpModelData2 compares them (attack and magic 16-bit,
// elements and families 8-bit). Retail's Mardan rule counts the fish caught alone.
bool MeetsNeeds(const item::BuildUpLink &link, WEAPON_HAVE *weapon) {
    const item::BuildUpNeeds &needs = link.needs;
    if (needs.mardan_caught && GetFishMardanGarayanNum() < *needs.mardan_caught) {
        return false;
    }

    WEAPON_HAVE target{};
    if (needs.from_target) {
        WepDataListToHaveCopy(link.into, &target);
    }

    WEAPON_HAVE held_values;
    WeaponAllValueSet(weapon, &held_values, 1);

    const auto required = [&needs](const std::optional<int> &stated, int target_value) -> std::optional<int> {
        return stated ? stated : (needs.from_target ? std::optional<int>(target_value) : std::nullopt);
    };

    const std::array<std::optional<int>, 2> required_status = {required(needs.attack, target.attack), required(needs.magic, target.magic)};
    const std::array<s16, 2>                held_status = {held_values.attack, held_values.magic};
    for (std::size_t i = 0; i < required_status.size(); i++) {
        if (required_status[i] && !BuildMenuCompVolume(static_cast<short>(*required_status[i]), held_status[i])) {
            return false;
        }
    }

    for (std::size_t i = 0; i < needs.elements.size(); i++) {
        const std::optional<int> requirement = required(needs.elements[i], target.elem[i]);
        if (requirement && !BuildMenuCompVolume(static_cast<char>(*requirement), static_cast<char>(held_values.elem[i]))) {
            return false;
        }
    }

    for (std::size_t i = 0; i < needs.families.size(); i++) {
        const std::optional<int> requirement = required(needs.families[i], target.vs_monster[i]);
        if (requirement && !BuildMenuCompVolume(static_cast<char>(*requirement), held_values.vs_monster[i])) {
            return false;
        }
    }

    return true;
}

} // namespace

int IsLastWeapon(int weapon_no) {
    for (const s16 last_weapon : kLastWeapons) {
        const int translated_no = TransWepNo(last_weapon);

        if (weapon_no == translated_no) {
            return 1;
        }

        if (translated_no <= 0) {
            break;
        }
    }

    return 0;
}

int IsNotBuildUpWeapon(int weapon_no) {
    if (weapon_no < ITEM_WEAPON_START) {
        return 1;
    }

    return item::BuildUpLinks(weapon_no).empty() ? 1 : 0;
}

void SetWeaponBuildValue(WEAPON_HAVE *weapon, int destination_no) {
    const WEAPON_DATA *destination = GetWeaponData(destination_no);

    weapon->endurance = std::max(weapon->endurance, destination->endurance);
    weapon->speed = std::max(weapon->speed, destination->speed);
    weapon->durability = std::max(weapon->durability, destination->durability);
}

std::vector<WEP_BUILDUP_INFO> BuildUpChoices(WEAPON_HAVE *weapon) {
    std::vector<WEP_BUILDUP_INFO> choices;
    if (weapon == nullptr) {
        return choices;
    }

    for (const item::BuildUpLink &link : item::BuildUpLinks(weapon->item_no)) {
        choices.push_back({.weapon_no = static_cast<s16>(link.into), .enabled = static_cast<s16>(MeetsNeeds(link, weapon) ? 1 : 0)});
    }

    return choices;
}

} // namespace dc::game
