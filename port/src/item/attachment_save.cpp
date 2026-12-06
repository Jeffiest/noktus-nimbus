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
 * The custom attachments' chunk of chronicle.dat (docs/ITEM_FRAMEWORK.md, "Custom attachments"): save.dat holds each custom
 * attachment as its base, with its own values in the copy, and a synthesis sphere made from a custom weapon as made from that
 * weapon's base, so retail and a save without the pack read real items; the chunk says which were custom, and loading gives
 * them their numbers back.
 */
namespace dc::item {

using namespace dc::game;

namespace {

constexpr std::uint32_t kVersion = 1;

/**
 * Where in the save an attachment sits.
 */
enum class Place : std::uint8_t {
    Carried,         /**< CUserStatus::consumable_items[slot] */
    Stored,          /**< CStockItem::attachments[slot] */
    CharacterWeapon, /**< CUserStatus::chara_weapons[owner][slot].attach[hole] */
    StoredWeapon,    /**< CStockItem::weapons[slot].attach[hole] */
};

/**
 * What a record gives back.
 */
enum class What : std::uint8_t {
    Attachment,   /**< The attachment itself is custom. */
    SphereSource, /**< A sphere's sphere_weapon_no is a custom weapon. */
};

struct Record {
    What        what = What::Attachment;
    std::string id;
    std::string base; /**< The base's id, which save.dat holds in its place. */
    Place       place = Place::Carried;
    int         owner = 0;
    int         slot = 0;
    int         hole = 0;
};

// Every attachment the save holds, with where it is.
template <class Visit>
void EachAttachment(CSaveData &save, Visit visit) {
    auto &status = *save.GetDngStatus();
    auto *carried = reinterpret_cast<ATTACH_LIST *>(status.consumable_items);
    for (int slot = 0; slot < static_cast<int>(std::size(status.consumable_items)); slot++) {
        visit(carried[slot], Place::Carried, 0, slot, 0);
    }
    for (int owner = 0; owner < static_cast<int>(std::size(status.chara_weapons)); owner++) {
        for (int slot = 0; slot < static_cast<int>(std::size(status.chara_weapons[owner])); slot++) {
            for (int hole = 0; hole < static_cast<int>(std::size(status.chara_weapons[owner][slot].attach)); hole++) {
                visit(status.chara_weapons[owner][slot].attach[hole], Place::CharacterWeapon, owner, slot, hole);
            }
        }
    }
    CStockItem &stock = *save.GetStockItem();
    for (int slot = 0; slot < static_cast<int>(std::size(stock.attachments)); slot++) {
        visit(stock.attachments[slot], Place::Stored, 0, slot, 0);
    }
    for (int slot = 0; slot < static_cast<int>(std::size(stock.weapons)); slot++) {
        for (int hole = 0; hole < static_cast<int>(std::size(stock.weapons[slot].attach)); hole++) {
            visit(stock.weapons[slot].attach[hole], Place::StoredWeapon, 0, slot, hole);
        }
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
        std::uint8_t  what = 0;
        std::uint8_t  place = 0;
        std::uint8_t  owner = 0;
        std::uint16_t slot = 0;
        std::uint8_t  hole = 0;
        if (!reader.Get(what) || what > static_cast<std::uint8_t>(What::SphereSource) || !reader.GetText(record.id) ||
            !reader.GetText(record.base) || !reader.Get(place) || place > static_cast<std::uint8_t>(Place::StoredWeapon) ||
            !reader.Get(owner) || !reader.Get(slot) || !reader.Get(hole)) {
            return std::nullopt;
        }
        record.what = static_cast<What>(what);
        record.place = static_cast<Place>(place);
        record.owner = owner;
        record.slot = slot;
        record.hole = hole;
        records.push_back(std::move(record));
    }
    if (!reader.Done()) {
        return std::nullopt;
    }
    return records;
}

// Leaves each custom attachment in image as its base, and each sphere of a custom weapon as of its base, and returns what was.
std::optional<save::ExtensionChunk> Take(CSaveData &image) {
    std::vector<Record> records;
    EachAttachment(image, [&records](ATTACH_LIST &attach, Place place, int owner, int slot, int hole) {
        if (attach.item_no >= kCustomFirst) {
            const Def *def = Find(attach.item_no);
            const int  base = AttachmentBase(attach.item_no);
            if (def == nullptr || base < 0) {
                // Nothing a save can keep: retail reads the slot as empty.
                std::println(stderr, "items: attachment number {} has no attachment; left out of the save", attach.item_no);
                attach.item_no = 0;
                return;
            }
            records.push_back({.what = What::Attachment, .id = def->id, .base = VanillaItemId(base), .place = place, .owner = owner,
                               .slot = slot, .hole = hole});
            attach.item_no = static_cast<s16>(base);
        }
        if (attach.item_no == ITEM_ATTACH_SYNTHESIS_SPHERE && attach.sphere_weapon_no >= kCustomFirst) {
            const Def *def = Find(attach.sphere_weapon_no);
            const int  base = WeaponBase(attach.sphere_weapon_no);
            if (def == nullptr || base < 0) {
                std::println(stderr, "items: a sphere's weapon number {} has no weapon; saved as from none", attach.sphere_weapon_no);
                attach.sphere_weapon_no = 0;
                return;
            }
            records.push_back({.what = What::SphereSource, .id = def->id, .base = VanillaItemId(base), .place = place, .owner = owner,
                               .slot = slot, .hole = hole});
            attach.sphere_weapon_no = static_cast<s16>(base);
        }
    });
    if (records.empty()) {
        return std::nullopt;
    }
    save::ChunkWriter out;
    out.Put(static_cast<std::uint32_t>(records.size()));
    for (const Record &record : records) {
        out.Put(static_cast<std::uint8_t>(record.what));
        out.PutText(record.id);
        out.PutText(record.base);
        out.Put(static_cast<std::uint8_t>(record.place));
        out.Put(static_cast<std::uint8_t>(record.owner));
        out.Put(static_cast<std::uint16_t>(record.slot));
        out.Put(static_cast<std::uint8_t>(record.hole));
    }
    return save::ExtensionChunk{.tag = {'W', 'A', 'T', 'T'}, .version = kVersion, .payload = out.Take()};
}

// The custom number a record stands for, an orphan's when its definition is missing; -1 when none can be had.
int NumberFor(const Record &record, int base) {
    const Def *def = Find(record.id);
    const Kind wanted = record.what == What::Attachment ? Kind::Attachment : Kind::Weapon;
    if (def != nullptr) {
        return KindOf(def->number) == wanted ? def->number : -1;
    }
    std::println(stderr, "items: the save's {} has no definition; it plays as {} until it has", record.id, record.base);
    return record.what == What::Attachment ? OrphanAttachmentNumber(record.id, base) : OrphanWeaponNumber(record.id, base);
}

// The chunk tag WATT is read after the items' (ITEM), as chunks are read in their tags' order: that one drops the last save's
// orphans, these among them, before these are made again.
void Restore(const save::ExtensionChunk *chunk) {
    if (chunk == nullptr) {
        return;
    }
    const std::optional<std::vector<Record>> records = chunk->version == kVersion ? Decode(chunk->payload) : std::nullopt;
    if (!records) {
        std::println(stderr, "items: the save's custom attachments cannot be read (version {}); they stay their bases", chunk->version);
        return;
    }
    for (const Record &record : *records) {
        const Def *base = Find(record.base);
        if (base == nullptr || base->number >= kCustomFirst) {
            std::println(stderr, "items: the save's {} names {}, which is no vanilla item; it stays as it is", record.id, record.base);
            continue;
        }
        const int number = NumberFor(record, base->number);
        if (number < 0) {
            std::println(stderr, "items: no number for the save's {}; it stays {}", record.id, record.base);
            continue;
        }
        bool restored = false;
        EachAttachment(*SaveData, [&](ATTACH_LIST &attach, Place place, int owner, int slot, int hole) {
            if (restored || place != record.place || owner != record.owner || slot != record.slot || hole != record.hole) {
                return;
            }
            if (record.what == What::Attachment && attach.item_no == base->number) {
                attach.item_no = static_cast<s16>(number);
                restored = true;
            } else if (record.what == What::SphereSource && attach.item_no == ITEM_ATTACH_SYNTHESIS_SPHERE &&
                       attach.sphere_weapon_no == base->number) {
                attach.sphere_weapon_no = static_cast<s16>(number);
                restored = true;
            }
        });
        if (!restored) {
            std::println(stderr, "items: the save's {} isn't where its record says; it stays {}", record.id, record.base);
        }
    }
}

// Whether the chunk names an attachment or weapon no loaded pack defines.
bool Missing(const save::ExtensionChunk &chunk) {
    const std::optional<std::vector<Record>> records = chunk.version == kVersion ? Decode(chunk.payload) : std::nullopt;
    return records && std::ranges::any_of(*records, [](const Record &record) {
        const Def *def = Find(record.id);
        return def == nullptr || IsOrphan(def->number);
    });
}

} // namespace

void RegisterAttachmentSaveChunk() {
    save::ExtensionRegister("WATT", Take, Restore, Missing);
}

} // namespace dc::item
