#include <algorithm>
#include <cstdint>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <vector>

#include "dngstatusdata.hpp"
#include "item/framework.hpp"
#include "item/host.hpp"
#include "save/extension.hpp"
#include "savedata.hpp"
#include "stockitem.hpp"

/**
 * The custom weapons' chunk of chronicle.dat (docs/ITEM_FRAMEWORK.md, "Custom weapons"): save.dat holds each custom weapon
 * as its base, with its own level, stats and attachments, so retail and a save without the pack read a real weapon; the
 * chunk says which were custom, and loading gives them their numbers back.
 */
namespace dc::item {

using namespace dc::game;

namespace {

constexpr std::uint32_t kVersion = 1;

/**
 * Where in the save a weapon sits.
 */
enum class Place : std::uint8_t {
    Character, /**< CUserStatus::chara_weapons[owner][slot] */
    Storage,   /**< CStockItem::weapons[slot] */
};

struct Record {
    std::string id;
    std::string base; /**< The base's id, which save.dat holds in its place. */
    Place       place = Place::Character;
    int         owner = 0;
    int         slot = 0;
};

// Every weapon the save holds, with where it is.
template <class Visit>
void EachWeapon(CSaveData &save, Visit visit) {
    auto &status = *save.GetDngStatus();
    for (int owner = 0; owner < static_cast<int>(std::size(status.chara_weapons)); owner++) {
        for (int slot = 0; slot < static_cast<int>(std::size(status.chara_weapons[owner])); slot++) {
            visit(status.chara_weapons[owner][slot], Place::Character, owner, slot);
        }
    }
    CStockItem &stock = *save.GetStockItem();
    for (int slot = 0; slot < static_cast<int>(std::size(stock.weapons)); slot++) {
        visit(stock.weapons[slot], Place::Storage, 0, slot);
    }
}

std::optional<std::vector<Record>> Decode(std::span<const std::uint8_t> bytes) {
    save::ChunkReader reader(bytes);
    std::uint32_t     count = 0;
    if (!reader.Get(count)) {
        return std::nullopt;
    }
    std::vector<Record> records;
    for (std::uint32_t index = 0; index < count; index++) {
        Record        record;
        std::uint8_t  place = 0;
        std::uint8_t  owner = 0;
        std::uint16_t slot = 0;
        if (!reader.GetText(record.id) || !reader.GetText(record.base) || !reader.Get(place) ||
            place > static_cast<std::uint8_t>(Place::Storage) || !reader.Get(owner) || !reader.Get(slot)) {
            return std::nullopt;
        }
        record.place = static_cast<Place>(place);
        record.owner = owner;
        record.slot = slot;
        records.push_back(std::move(record));
    }
    if (!reader.Done()) {
        return std::nullopt;
    }
    return records;
}

// Leaves each custom weapon in image as its base and returns what was custom.
std::optional<save::ExtensionChunk> Take(CSaveData &image) {
    std::vector<Record> records;
    EachWeapon(image, [&records](WEAPON_HAVE &weapon, Place place, int owner, int slot) {
        if (weapon.item_no < kCustomFirst) {
            return;
        }
        const Def *def = Find(weapon.item_no);
        const int  base = WeaponBase(weapon.item_no);
        if (def == nullptr || base < 0) {
            // Nothing a save can keep: retail reads the slot as empty.
            std::println(stderr, "items: weapon number {} has no weapon; left out of the save", weapon.item_no);
            weapon.item_no = 0;
            return;
        }
        records.push_back({.id = def->id, .base = VanillaItemId(base), .place = place, .owner = owner, .slot = slot});
        weapon.item_no = static_cast<s16>(base);
    });
    if (records.empty()) {
        return std::nullopt;
    }
    save::ChunkWriter out;
    out.Put(static_cast<std::uint32_t>(records.size()));
    for (const Record &record : records) {
        out.PutText(record.id);
        out.PutText(record.base);
        out.Put(static_cast<std::uint8_t>(record.place));
        out.Put(static_cast<std::uint8_t>(record.owner));
        out.Put(static_cast<std::uint16_t>(record.slot));
    }
    return save::ExtensionChunk{.tag = {'W', 'E', 'A', 'P'}, .version = kVersion, .payload = out.Take()};
}

// The items' chunk (tag ITEM) is read first, as chunks are read in their tags' order: it drops the last save's orphans,
// these among them, before these are made again.
void Restore(const save::ExtensionChunk *chunk) {
    if (chunk == nullptr) {
        return;
    }
    const std::optional<std::vector<Record>> records = chunk->version == kVersion ? Decode(chunk->payload) : std::nullopt;
    if (!records) {
        std::println(stderr, "items: the save's custom weapons cannot be read (version {}); they stay their bases", chunk->version);
        return;
    }
    for (const Record &record : *records) {
        const Def *base = Find(record.base);
        if (base == nullptr || base->number >= kCustomFirst) {
            std::println(stderr, "items: the save's {} names {}, which is no vanilla weapon; it stays as it is", record.id, record.base);
            continue;
        }
        const Def *def = Find(record.id);
        int        number = def != nullptr && KindOf(def->number) == Kind::Weapon ? def->number : -1;
        if (def == nullptr) {
            number = OrphanWeaponNumber(record.id, base->number);
            std::println(stderr, "items: the save's {} has no definition; it plays as {} until it has", record.id, record.base);
        }
        if (number < 0) {
            std::println(stderr, "items: no number for the save's {}; it stays {}", record.id, record.base);
            continue;
        }
        if (record.place == Place::Character && WeaponOwner(number) != record.owner) {
            // A pack that has since moved the weapon to another character's base: in this one's slot, it stays the base.
            std::println(stderr, "items: the save's {} is now another character's weapon; it stays {}", record.id, record.base);
            continue;
        }
        bool restored = false;
        EachWeapon(*SaveData, [&](WEAPON_HAVE &weapon, Place place, int owner, int slot) {
            if (!restored && place == record.place && owner == record.owner && slot == record.slot && weapon.item_no == base->number) {
                weapon.item_no = static_cast<s16>(number);
                restored = true;
            }
        });
        if (!restored) {
            std::println(stderr, "items: the save's {} isn't where its record says; it stays {}", record.id, record.base);
        }
    }
}

// Whether the chunk names a weapon no loaded pack defines.
bool Missing(const save::ExtensionChunk &chunk) {
    const std::optional<std::vector<Record>> records = chunk.version == kVersion ? Decode(chunk.payload) : std::nullopt;
    return records && std::ranges::any_of(*records, [](const Record &record) {
        const Def *def = Find(record.id);
        return def == nullptr || IsOrphan(def->number);
    });
}

} // namespace

void RegisterWeaponSaveChunk() {
    save::ExtensionRegister("WEAP", Take, Restore, Missing);
}

} // namespace dc::item
