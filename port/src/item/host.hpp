#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "item/framework.hpp"
#include "itemdata.hpp"
#include "shop.hpp"

/**
 * Retail's item tables as gameplay documents (docs/ITEM_FRAMEWORK.md): ComItemInfo with each item's
 * model name, ITEM_LIST, AttachList, WeaponList, the baits and PriceList.
 */
namespace dc::item {

/**
 * Fills every table from the highest-priority usable datapack document, then the data's own, or as
 * compiled where there is none, then registers every vanilla item as the tables now hold it, and the
 * items' chunk of the save. datapacks::Load runs first.
 */
void Load();

/**
 * Registers the items' chunk of the save's chronicle.dat: the custom items and copies in the bag, its
 * quick slots and storage, taken out of save.dat as it is written and put back as it loads. Load does.
 */
void RegisterSaveChunk();

/**
 * Registers the custom weapons' chunk of the save's chronicle.dat (WEAP): save.dat holds each custom weapon as its base,
 * the chunk which ones were custom. Load does.
 */
void RegisterWeaponSaveChunk();

/**
 * Registers the custom attachments' chunk of the save's chronicle.dat (WATT): save.dat holds each custom attachment as its base
 * and a sphere of a custom weapon as of its base, the chunk which were custom. Load does.
 */
void RegisterAttachmentSaveChunk();

/**
 * Writes the tables' documents as compiled under directory/gameplay/, pretty-printed, as a starting
 * point for a datapack. Returns false when one cannot be written.
 */
bool Export(const std::filesystem::path &directory);

// The game finds an item's name at its number + 100 in the system messages, which use ids up to 2080,
// so custom numbers start past them.
inline constexpr int kCustomFirst = 0x800;      /**< Custom items' numbers start here... */
inline constexpr int kCustomEnd = kHandleFirst; /**< ...and stop before the copies' handles. */

/**
 * What retail's number ranges make an item.
 */
enum class Kind {
    None,       /**< Not an item: below the attachments, or an unused custom number. */
    Attachment, /**< ITEM_ATTACH_START up to ITEM_DUNGEON_START. */
    Item,       /**< ITEM_DUNGEON_START up to ITEM_WEAPON_START, and every custom item. */
    Weapon,     /**< ITEM_WEAPON_START up to the custom numbers. */
};

/**
 * The kind of an item number. Retail tells kinds apart by ranges, often taking anything from
 * ITEM_WEAPON_START up for a weapon; the code that would take a custom item for one asks this instead.
 */
Kind KindOf(int number);

/**
 * Frees the handles of copies no longer in the bag, its quick slots or storage. Only where no menu
 * holds an item: between areas, and when saving.
 */
void ReclaimHeldCopies();

/**
 * The number standing for an item a loaded save holds whose definition is missing, an orphan: kept
 * with its ID, so it is itself again once its definition returns, and inert meanwhile. The same ID
 * gives the same number; -1 once the custom numbers are used up.
 */
int OrphanNumber(std::string_view id);

/**
 * OrphanNumber for a weapon a loaded save holds whose definition is missing: its base in all but its id (row, icon, name,
 * model), so it plays as its base and is itself again once its definition returns. -1 once the numbers are used up.
 */
int OrphanWeaponNumber(std::string_view id, int base);

/**
 * Whether a number, or a handle's item, is an orphan.
 */
bool IsOrphan(int number);

/**
 * Forgets the orphans, as another save loads.
 */
void DropOrphans();

/**
 * Lists the items' localization keys and their English text.
 */
std::vector<std::pair<std::string, std::string>> Strings();

/**
 * A custom item's name and description in one language.
 */
struct ItemText {
    std::string name;
    std::string description;
};

/**
 * The character (0 to 5) a weapon belongs to by retail's runs of numbers, each character's weapons
 * following their broken one, which is what names its models; a custom weapon's base's; -1 for a number no weapon is.
 */
int WeaponOwner(int number);

/**
 * A weapon's place in its owner's run, the broken weapon 0, which names its models (c01w03 and the
 * menus' and dungeon's files); a custom weapon's base's, as it wears its base's model; -1 for a number no weapon is.
 */
int WeaponModelIndex(int number);

/**
 * A custom item's row of ComItemInfo: a bag item with no row in retail's tables, its icon, and its
 * own number as its message number. Null for a number that is not a custom item.
 */
game::COM_ITEM_INFO *CustomCommonInfo(int number);

/**
 * A custom item's row of ITEM_LIST, or null (a custom weapon has none).
 */
game::ITEM_DATA *CustomItemData(int number);

/**
 * A custom weapon's row of WeaponList's kind (its base's, with what its document states), or null.
 */
game::WEAPON_DATA *CustomWeaponData(int number);

/**
 * Where a weapon's or attachment's model is drawn.
 */
enum class ModelUse : std::uint8_t {
    Held,   /**< In the character's hand. */
    Menu,   /**< In the weapon menus. */
    Pickup, /**< In a chest. */
};

/**
 * A custom weapon's or attachment's own model for a place (a pack's glTF path), drawn on its base's model's frames
 * (data::pack_models::ItemModel); empty for the base's own (none given, or an orphan).
 */
const std::string &PackModelOf(int number, ModelUse use);

/**
 * A custom item's, weapon's or attachment's icon picture (a path in the packs, PNG or KTX2), drawn in place of its cell; empty for
 * none (a cell of the game's sheets, an orphan's base's).
 */
const std::string &CustomIconPicture(int number);

/**
 * A custom attachment's row of AttachList's kind (its base's, with what its document states), or null.
 */
game::ATTACH_DATA *CustomAttachData(int number);

/**
 * The vanilla attachment an attachment sorts, shows and is saved as: a custom attachment's base, a vanilla one itself; -1 for a
 * custom number that is not an attachment.
 */
int AttachmentBase(int number);

/**
 * The stat (0 attack, 1 endurance, 2 speed, 3 magic) an attachment's value of 1 to 3 is rolled into when it is obtained: retail's
 * stat attachments' own, a custom attachment's `roll`; -1 for none.
 */
int AttachmentRoll(int number);

/**
 * OrphanNumber for an attachment a loaded save holds whose definition is missing: its base in all but its id, so it plays as its
 * base and is itself again once its definition returns. -1 once the numbers are used up.
 */
int OrphanAttachmentNumber(std::string_view id, int base);

/**
 * The vanilla weapon a weapon is drawn, moved and ruled as: a custom weapon's base, a vanilla weapon itself; -1 for a custom
 * number that is not a weapon.
 */
int WeaponBase(int number);

/**
 * The elements' names in a document, in retail's order (fire, ice, thunder, wind, holy).
 */
inline constexpr std::array<std::string_view, 5> kWeaponElements = {"fire", "ice", "thunder", "wind", "holy"};

/**
 * The monster families' names in a document, in WEAPON_DATA::vs_monster's order.
 */
inline constexpr std::array<std::string_view, 10> kMonsterFamilies = {"dragon", "undead", "marine", "rock", "plant",
                                                                      "beast",  "sky",    "metal",  "mimic", "mage"};

/**
 * A weapon's special behaviours (docs/ITEM_FRAMEWORK.md, "Weapon traits"): its kind's, never carried to another weapon by a
 * sphere or anything else (abilities are what transfer). Vanilla weapons have retail's; a custom weapon its base's, with
 * what its document states over them.
 */
struct WeaponTraits {
    int  gun_fire = 0;           /**< An Osmond gun's firing: 0 held, 1 charged (a full gauge), 2 the alternate action. */
    int  gun_effect = 0;         /**< An Osmond gun's shot effect, 0 to 5. */
    bool needs_element = false;  /**< Always has an element: the menus refuse none. */
    bool talks = false;          /**< Speaks now and then while locked on to a named monster (Steve). */
    int  unique_instead = -1;    /**< A chest gives this weapon in its place when one is already owned; -1 for none. */
    bool last_stand = false;     /**< Attack, magic and their ceilings 1.5 times at 20% durability or less (the Lamb's Sword). */
    int  sealed_until_flag = -1; /**< Sealed until this game flag is set (no wear or kill experience, can't be levelled with
                                      powder, scrapped, thrown away, charged or sold); -1 for none. */
    bool clears_mardan_count = false; /**< Building up from it resets the Mardan Garayan caught (Mardan Eins and Twei). */
    bool last_form = false;           /**< Building up into it plays the final fanfare. */

    bool operator==(const WeaponTraits &) const = default;
};

/**
 * A weapon's traits; none for a number that is not a weapon.
 */
const WeaponTraits &TraitsOf(int number);

/**
 * An ability's name in a document and its bit.
 */
struct WeaponAbility {
    std::string_view name;
    int              flag;
};

/**
 * The weapons' 13 abilities by name, in their bits' order (game::WeaponFlag).
 */
inline constexpr std::array<WeaponAbility, 13> kWeaponAbilities = {{
    {"money_up", game::WEAPONFLAG_MONEY_UP},
    {"money_down", game::WEAPONFLAG_MONEY_DOWN},
    {"quench", game::WEAPONFLAG_QUENCH},
    {"thirst", game::WEAPONFLAG_THIRST},
    {"poison", game::WEAPONFLAG_POISON},
    {"stop", game::WEAPONFLAG_STOP},
    {"steal", game::WEAPONFLAG_STEAL},
    {"fragile", game::WEAPONFLAG_FRAGILE},
    {"durable", game::WEAPONFLAG_DURABLE},
    {"drain", game::WEAPONFLAG_DRAIN},
    {"heal", game::WEAPONFLAG_HEAL},
    {"critical", game::WEAPONFLAG_CRITICAL},
    {"abs_up", game::WEAPONFLAG_ABS_UP},
}};

/**
 * A custom weapon's build-up links as its document writes them.
 */
struct CustomWeaponLinks {
    std::string id;
    std::string file;   /**< Its document, as reports name it. */
    std::string builds; /**< A JSON object of builds_from and builds_into, each a list of {"weapon", "needs"}. */
};

/**
 * Every loaded custom weapon's links, in ID order; valid until the next Load.
 */
std::vector<CustomWeaponLinks> CustomWeaponBuilds();

/**
 * A custom item's prices, or null.
 */
const game::ITEM_MONEY_ENTRY *CustomPrice(int number);

/**
 * A vanilla item's ID from its number, whether or not the registry is loaded: vanilla:item_<number>
 * for a number the decomp has not named.
 */
std::string VanillaItemId(int number);

/**
 * A custom item's model name, as ITEM_NAME_TBL_NEW holds retail's; null for none or not a custom item.
 */
const char *CustomModel(int number);

/**
 * The model in dun/item/main_data of a bag item or attachment, retail's (ITEM_NAME_TBL_NEW) or a custom
 * item's; null where it has none.
 */
const char *ModelName(int number);

/**
 * A custom item's text in a language (its language file, such as fr_fr), else in English, else the
 * first it has; null for a number that is not a custom item.
 */
const ItemText *CustomText(int number, std::string_view language);

/**
 * A message the game looks up that a custom item answers, for when the message file lacks it: the
 * item's name at its number + 100 in the system messages (system true), else its description at its
 * number + 500, in the current language. The codes end with MES_CODE_END and last until the next Load;
 * null for any other id.
 */
short *CustomMessage(int id, bool system);

/**
 * For a message the game looks up by an orphan weapon's or attachment's number (its name at number + 100, its description at
 * + 500), the base's message id it plays under; -1 for any other id.
 */
int OrphanBaseMessage(int id, bool system);

} // namespace dc::item
