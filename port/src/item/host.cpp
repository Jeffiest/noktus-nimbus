#include "item/host.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <format>
#include <fstream>
#include <limits>
#include <map>
#include <optional>
#include <print>
#include <ranges>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "btitem.hpp"
#include "data/data_read.hpp"
#include "dngstatusdata.hpp"
#include "fishing.hpp"
#include "item/buildup.hpp"
#include "item/dungeon_keys.hpp"
#include "item/framework.hpp"
#include "battlemenu.hpp"
#include "itemdata.hpp"
#include "localize/localize.hpp"
#include "menu_misc.hpp"
#include "platform/datapacks.hpp"
#include "platform/native_config.hpp"
#include "platform/paths.hpp"
#include "savedata.hpp"
#include "shop.hpp"
#include "stockitem.hpp"
#include "text/gametext.hpp"

namespace dc::item {

using namespace dc::game;
using namespace dc::platform;

namespace {

using Json = native_config::Json;

enum class Representation : uint8_t {
    Signed,
    Unsigned,
    Float,
};

/**
 * One field of a table's rows, by its retail name.
 */
struct Field {
    const char    *name;
    std::size_t    offset;
    std::size_t    size;  /**< Bytes of one element. */
    std::size_t    count; /**< Elements of an array; 1 for a single value. */
    Representation representation;
    bool           fixed; /**< Decides where a save's copies sit, so a document cannot change it. */
};

template <class Member>
constexpr Field MakeField(const char *name, std::size_t offset, bool fixed) {
    using Element = std::remove_all_extents_t<Member>;
    // char's signedness differs between platforms; the documents read it as unsigned everywhere.
    const Representation representation = std::is_floating_point_v<Element>                             ? Representation::Float
                                          : std::is_signed_v<Element> && !std::is_same_v<Element, char> ? Representation::Signed
                                                                                                        : Representation::Unsigned;
    return {name, offset, sizeof(Element), sizeof(Member) / sizeof(Element), representation, fixed};
}

#define ITEM_FIELD(T, member) MakeField<decltype(T::member)>(#member, offsetof(T, member), false)
#define ITEM_FIXED(T, member) MakeField<decltype(T::member)>(#member, offsetof(T, member), true)

constexpr std::array kCommonFields = {
    ITEM_FIXED(COM_ITEM_INFO, kind),
    ITEM_FIELD(COM_ITEM_INFO, unk_01),
    ITEM_FIXED(COM_ITEM_INFO, index),
    ITEM_FIELD(COM_ITEM_INFO, icon_index),
    ITEM_FIELD(COM_ITEM_INFO, msg),
};

constexpr std::array kItemFields = {
    ITEM_FIELD(ITEM_DATA, sort_key),
    ITEM_FIELD(ITEM_DATA, unk_02),
    ITEM_FIELD(ITEM_DATA, use_flags),
    ITEM_FIELD(ITEM_DATA, kind_flags),
    ITEM_FIELD(ITEM_DATA, vol),
    ITEM_FIELD(ITEM_DATA, vol_range),
    ITEM_FIELD(ITEM_DATA, unk_0E),
    ITEM_FIELD(ITEM_DATA, stack_kind),
};

// An attachment's item_no is its row's.
constexpr std::array kAttachFields = {
    ITEM_FIELD(ATTACH_DATA, sphere_weapon_no),
    ITEM_FIELD(ATTACH_DATA, sphere_flags),
    ITEM_FIELD(ATTACH_DATA, sphere_level),
    ITEM_FIELD(ATTACH_DATA, attack),
    ITEM_FIELD(ATTACH_DATA, endurance),
    ITEM_FIELD(ATTACH_DATA, speed),
    ITEM_FIELD(ATTACH_DATA, magic),
    ITEM_FIELD(ATTACH_DATA, elem),
    ITEM_FIELD(ATTACH_DATA, vs_monster),
    ITEM_FIELD(ATTACH_DATA, unk_1F),
};

constexpr std::array kWeaponFields = {
    ITEM_FIELD(WEAPON_DATA, durability),
    ITEM_FIELD(WEAPON_DATA, attack),
    ITEM_FIELD(WEAPON_DATA, endurance),
    ITEM_FIELD(WEAPON_DATA, speed),
    ITEM_FIELD(WEAPON_DATA, magic),
    ITEM_FIXED(WEAPON_DATA, owner),
    ITEM_FIELD(WEAPON_DATA, hole),
    ITEM_FIXED(WEAPON_DATA, hole_num),
    ITEM_FIELD(WEAPON_DATA, elem),
    ITEM_FIELD(WEAPON_DATA, vs_monster),
    ITEM_FIELD(WEAPON_DATA, exp_base),
    ITEM_FIELD(WEAPON_DATA, exp_per_level),
    ITEM_FIELD(WEAPON_DATA, unk_34),
    ITEM_FIELD(WEAPON_DATA, unk_36),
    ITEM_FIELD(WEAPON_DATA, flags),
    ITEM_FIELD(WEAPON_DATA, unk_3A),
    ITEM_FIELD(WEAPON_DATA, buildup_mask0),
    ITEM_FIELD(WEAPON_DATA, buildup_mask1),
    ITEM_FIELD(WEAPON_DATA, attack_max),
    ITEM_FIELD(WEAPON_DATA, magic_max),
    ITEM_FIELD(WEAPON_DATA, chain_pos),
    ITEM_FIELD(WEAPON_DATA, unk_4A),
};

// A bait's item stays as compiled while the picker's list of baits is code.
constexpr std::array kBaitFields = {ITEM_FIELD(EsaInfo, radius)};

constexpr std::array kPriceFields = {ITEM_FIELD(ITEM_MONEY_ENTRY, buy_price), ITEM_FIELD(ITEM_MONEY_ENTRY, sell_price)};

#undef ITEM_FIELD
#undef ITEM_FIXED

/**
 * The tables as compiled, copied before anything is loaded into them.
 */
struct Compiled {
    std::array<COM_ITEM_INFO, std::size(ComItemInfo)>      common;
    std::array<const char *, std::size(ITEM_NAME_TBL_NEW)> models;
    std::array<ITEM_DATA, std::size(ITEM_LIST)>            items;
    std::array<ATTACH_DATA, std::size(AttachList)>         attachments;
    std::array<WEAPON_DATA, std::size(WeaponList)>         weapons;
    decltype(esa_info)                                     bait;
    std::array<ITEM_MONEY_ENTRY, std::size(PriceList)>     prices;
};

const Compiled &Original() {
    static const Compiled compiled = [] {
        Compiled copy{};
        std::ranges::copy(ComItemInfo, copy.common.begin());
        std::ranges::copy(ITEM_NAME_TBL_NEW, copy.models.begin());
        std::ranges::copy(ITEM_LIST, copy.items.begin());
        std::ranges::copy(AttachList, copy.attachments.begin());
        std::ranges::copy(WeaponList, copy.weapons.begin());
        copy.bait = esa_info;
        std::ranges::copy(PriceList, copy.prices.begin());
        return copy;
    }();
    return compiled;
}

/**
 * An item and the index of its row in a table.
 */
struct Row {
    int         item;
    std::size_t index;
};

/**
 * A table: its document's path under gameplay/, kind and key for its rows, and the retail rows they fill.
 */
struct Table {
    std::string_view       path;
    std::string_view       kind;
    const char            *rows;
    std::span<const Field> fields;
    std::size_t            row_size;
    unsigned char         *live;
    const unsigned char   *original;
    std::vector<Row>       items;
    bool                   models = false; /**< item_common: rows also name the item's model. */

    [[nodiscard]] unsigned char *LiveRow(const Row &row) const { return live + row_size * row.index; }

    [[nodiscard]] const unsigned char *CompiledRow(const Row &row) const { return original + row_size * row.index; }
};

template <class T>
Table MakeTable(std::string_view path, std::string_view kind, const char *rows, std::span<const Field> fields,
                std::span<T> live, std::span<const T> original, std::vector<Row> items) {
    return {.path = path,
            .kind = kind,
            .rows = rows,
            .fields = fields,
            .row_size = sizeof(T),
            .live = reinterpret_cast<unsigned char *>(live.data()),
            .original = reinterpret_cast<const unsigned char *>(original.data()),
            .items = std::move(items)};
}

std::size_t CommonIndex(int item) {
    return static_cast<std::size_t>(item - ITEM_ATTACH_START);
}

// Every item number in ComItemInfo, each at its own row.
std::vector<Row> EveryItem() {
    std::vector<Row> items;
    for (std::size_t index = 0; index < std::size(ComItemInfo); index++) {
        items.push_back({.item = ITEM_ATTACH_START + static_cast<int>(index), .index = index});
    }
    return items;
}

// The items whose rows lie in a table of this kind; items 131 and 256 index one past the end of theirs.
std::vector<Row> ItemsOfKind(int kind, std::size_t length) {
    std::vector<Row> items;
    for (const Row &row : EveryItem()) {
        const COM_ITEM_INFO &info = Original().common[row.index];
        if (info.kind == kind && info.index >= 0 && std::cmp_less(info.index, length)) {
            items.push_back({.item = row.item, .index = static_cast<std::size_t>(info.index)});
        }
    }
    return items;
}

std::vector<Row> Baits() {
    std::vector<Row> items;
    for (std::size_t index = 0; index < Original().bait.size(); index++) {
        items.push_back({.item = Original().bait[index].item_no, .index = index});
    }
    return items;
}

const std::vector<Table> &Tables() {
    static const std::vector<Table> tables = [] {
        const Compiled    &original = Original();
        std::vector<Table> list;
        list.push_back(MakeTable<COM_ITEM_INFO>("items/item_common.json", "item_common", "records", kCommonFields,
                                                ComItemInfo, original.common, EveryItem()));
        list.back().models = true;
        list.push_back(MakeTable<ITEM_DATA>("items/items.json", "items", "items", kItemFields, ITEM_LIST, original.items,
                                            ItemsOfKind(ITEMKIND_ITEM, std::size(ITEM_LIST))));
        list.push_back(MakeTable<ATTACH_DATA>("items/attachments.json", "attachments", "attachments", kAttachFields,
                                              AttachList, original.attachments,
                                              ItemsOfKind(ITEMKIND_ATTACH, std::size(AttachList))));
        list.push_back(MakeTable<WEAPON_DATA>("items/weapons.json", "weapons", "weapons", kWeaponFields, WeaponList,
                                              original.weapons, ItemsOfKind(ITEMKIND_WEAPON, std::size(WeaponList))));
        list.push_back(MakeTable<EsaInfo>("items/bait.json", "bait", "bait", kBaitFields, esa_info, original.bait, Baits()));
        list.push_back(MakeTable<ITEM_MONEY_ENTRY>("items/prices.json", "prices", "prices", kPriceFields, PriceList,
                                                   original.prices, EveryItem()));
        return list;
    }();
    return tables;
}

bool HasModel(const Row &row) {
    return row.index < std::size(ITEM_NAME_TBL_NEW);
}

template <class T>
T LoadAs(const unsigned char *at) {
    T value;
    std::memcpy(&value, at, sizeof value);
    return value;
}

template <class T>
void StoreAs(unsigned char *at, T value) {
    std::memcpy(at, &value, sizeof value);
}

Json Value(const unsigned char *at, const Field &field) {
    if (field.representation == Representation::Float) {
        return LoadAs<float>(at);
    }
    const bool is_signed = field.representation == Representation::Signed;
    switch (field.size) {
        case 1:
            return is_signed ? Json(LoadAs<std::int8_t>(at)) : Json(LoadAs<std::uint8_t>(at));
        case 2:
            return is_signed ? Json(LoadAs<std::int16_t>(at)) : Json(LoadAs<std::uint16_t>(at));
        default:
            return is_signed ? Json(LoadAs<std::int32_t>(at)) : Json(LoadAs<std::uint32_t>(at));
    }
}

// Writes a document's value into a field, refusing one the field cannot hold.
void Put(unsigned char *at, const Field &field, const Json &value, std::string_view where) {
    if (field.representation == Representation::Float) {
        StoreAs(at, native_config::Float(value));
        return;
    }
    if (!value.is_number_integer()) {
        throw std::runtime_error(std::format("{} is not an integer", where));
    }
    const auto      bits = static_cast<int>(field.size * 8);
    const bool      is_signed = field.representation == Representation::Signed;
    const long long low = is_signed ? -(1LL << (bits - 1)) : 0;
    const long long high = is_signed ? (1LL << (bits - 1)) - 1 : (1LL << bits) - 1;
    const bool      fits = value.is_number_unsigned() ? std::cmp_less_equal(value.get<std::uint64_t>(), high)
                                                      : value.get<long long>() >= low && value.get<long long>() <= high;
    if (!fits) {
        throw std::runtime_error(std::format("{} {} is outside {} to {}", where, value.dump(), low, high));
    }
    const auto number = value.get<long long>();
    switch (field.size) {
        case 1:
            return StoreAs(at, static_cast<std::uint8_t>(number));
        case 2:
            return StoreAs(at, static_cast<std::uint16_t>(number));
        default:
            return StoreAs(at, static_cast<std::uint32_t>(number));
    }
}

// A model name BtGetItemNamePath can put in a path.
bool ValidModel(std::string_view name) {
    return std::ranges::all_of(name, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

Json Document(const Table &table) {
    Json rows = Json::array();
    for (const Row &item : table.items) {
        Json row = {
            {"item_no", item.item}
        };
        const unsigned char *bytes = table.CompiledRow(item);
        for (const Field &field : table.fields) {
            if (field.count == 1) {
                row[field.name] = Value(bytes + field.offset, field);
                continue;
            }
            Json values = Json::array();
            for (std::size_t i = 0; i < field.count; i++) {
                values.push_back(Value(bytes + field.offset + i * field.size, field));
            }
            row[field.name] = std::move(values);
        }
        if (table.models && HasModel(item)) {
            const char *model = Original().models[item.index];
            row["model"] = model != nullptr ? Json(model) : Json(nullptr);
        }
        rows.push_back(std::move(row));
    }
    return {
        {"schema_version", native_config::kSchemaVersion},
        {"kind",           table.kind                   },
        {table.rows,       std::move(rows)              }
    };
}

/**
 * A table's rows as a document gives them, checked whole: each row's bytes in the table's order, and
 * for item_common the model names.
 */
struct Parsed {
    std::vector<std::vector<unsigned char>> rows;
    std::vector<std::optional<std::string>> models;
    std::set<std::string>                   unknown;
};

// A document's rows by item, each one this table holds and listed once.
std::map<int, const Json *> RowsByItem(const Table &table, const Json &document) {
    std::map<int, const Json *> by_item;
    for (const Json &row : native_config::Array(document, table.rows)) {
        const int item = native_config::Int(row, "item_no");
        if (std::ranges::none_of(table.items, [item](const Row &known) { return known.item == item; })) {
            throw std::runtime_error(std::format("item {} is not one this table holds", item));
        }
        if (!by_item.emplace(item, &row).second) {
            throw std::runtime_error(std::format("item {} is listed twice", item));
        }
    }
    return by_item;
}

// Writes a document row's fields into bytes: every field, or for a patch those the row names. Notes
// the names the table has no field for.
void PutFields(const Table &table, const Row &item, const Json &row, unsigned char *bytes, bool every,
               std::set<std::string> &unknown) {
    const unsigned char *original = table.CompiledRow(item);
    for (const Field &field : table.fields) {
        if (!every && !row.contains(field.name)) {
            continue;
        }
        const Json       &value = native_config::At(row, field.name);
        const std::string where = std::format("item {} {}", item.item, field.name);
        if (field.count == 1) {
            Put(bytes + field.offset, field, value, where);
        } else {
            if (!value.is_array() || value.size() != field.count) {
                throw std::runtime_error(std::format("{} needs {} values", where, field.count));
            }
            for (std::size_t i = 0; i < field.count; i++) {
                Put(bytes + field.offset + i * field.size, field, value[i], where);
            }
        }
        if (field.fixed && std::memcmp(bytes + field.offset, original + field.offset, field.size * field.count) != 0) {
            throw std::runtime_error(std::format("{} is fixed by the save's shape and cannot change", where));
        }
    }
    for (const auto &[key, value] : row.items()) {
        const bool known = key == "item_no" || (table.models && key == "model") ||
                           std::ranges::any_of(table.fields, [&key](const Field &field) { return key == field.name; });
        if (!known) {
            unknown.insert(key);
        }
    }
}

// A row's model name: none for null.
std::optional<std::string> ModelName(const Row &item, const Json &model) {
    if (model.is_null()) {
        return std::nullopt;
    }
    if (!model.is_string() || !ValidModel(model.get_ref<const std::string &>())) {
        throw std::runtime_error(std::format("item {} model must be lower-case letters, digits and underscores", item.item));
    }
    return model.get<std::string>();
}

Parsed Parse(const Table &table, const Json &document) {
    const std::map<int, const Json *> by_item = RowsByItem(table, document);
    Parsed                            parsed;
    for (const Row &item : table.items) {
        const auto found = by_item.find(item.item);
        if (found == by_item.end()) {
            throw std::runtime_error(std::format("item {} is missing", item.item));
        }
        const Json                &row = *found->second;
        const unsigned char       *original = table.CompiledRow(item);
        std::vector<unsigned char> bytes(original, original + table.row_size);
        PutFields(table, item, row, bytes.data(), true, parsed.unknown);
        if (table.models && HasModel(item)) {
            parsed.models.push_back(ModelName(item, native_config::At(row, "model")));
        }
        parsed.rows.push_back(std::move(bytes));
    }
    return parsed;
}

// Points one entry of the model table at a name: retail's own string where the name is unchanged.
void SetModel(std::size_t index, const std::optional<std::string> &model) {
    static std::deque<std::string> names; // the strings a changed name points at, kept for the run
    const char                    *original = Original().models[index];
    if (!model) {
        ITEM_NAME_TBL_NEW[index] = nullptr;
    } else if (original != nullptr && *model == original) {
        ITEM_NAME_TBL_NEW[index] = original;
    } else {
        ITEM_NAME_TBL_NEW[index] = names.emplace_back(*model).c_str();
    }
}

void LoadModels(const std::vector<std::optional<std::string>> &models) {
    for (std::size_t i = 0; i < models.size(); i++) {
        SetModel(i, models[i]);
    }
}

void Fill(const Table &table, const Parsed *parsed) {
    for (std::size_t i = 0; i < table.items.size(); i++) {
        const Row &item = table.items[i];
        std::memcpy(table.LiveRow(item), parsed != nullptr ? parsed->rows[i].data() : table.CompiledRow(item), table.row_size);
    }
    if (!table.models) {
        return;
    }
    if (parsed != nullptr) {
        LoadModels(parsed->models);
    } else {
        std::ranges::copy(Original().models, ITEM_NAME_TBL_NEW);
    }
}

/**
 * A patch's rows, checked whole before any is applied: each item's row as the table holds it with the
 * patch's fields written over it.
 */
struct Patch {
    std::vector<std::pair<Row, std::vector<unsigned char>>>         rows;
    std::vector<std::pair<std::size_t, std::optional<std::string>>> models;
    std::set<std::string>                                           unknown;
};

Patch ParsePatch(const Table &table, const Json &document) {
    Patch patch;
    for (const auto &[number, row] : RowsByItem(table, document)) {
        const Row                 &item = *std::ranges::find_if(table.items, [number](const Row &known) { return known.item == number; });
        const unsigned char       *live = table.LiveRow(item);
        std::vector<unsigned char> bytes(live, live + table.row_size);
        PutFields(table, item, *row, bytes.data(), false, patch.unknown);
        if (table.models && row->contains("model")) {
            if (!HasModel(item)) {
                throw std::runtime_error(std::format("item {} has no model to name", item.item));
            }
            patch.models.emplace_back(item.index, ModelName(item, (*row)["model"]));
        }
        patch.rows.emplace_back(item, std::move(bytes));
    }
    return patch;
}

// Applies every patch to a table (items.json's is items.patch.json, kind items_patch), the lowest
// priority pack's first so a higher one's field wins; patches of different items combine.
void ApplyPatches(const Table &table) {
    std::string path(table.path);
    path.replace(path.size() - std::string_view(".json").size(), std::string_view::npos, ".patch.json");
    native_config::ReadEach(path, std::format("{}_patch", table.kind), [&](const Json &document) {
        const Patch patch = ParsePatch(table, document);
        for (const auto &[item, bytes] : patch.rows) {
            std::memcpy(table.LiveRow(item), bytes.data(), table.row_size);
        }
        for (const auto &[index, model] : patch.models) {
            SetModel(index, model);
        }
        if (!patch.unknown.empty()) {
            std::string names;
            for (const std::string &name : patch.unknown) {
                names += names.empty() ? name : ", " + name;
            }
            native_config::Report(std::format("gameplay/{}", path), "fields this version does not read: " + names);
        }
    });
}

// The vanilla items' IDs by number; a number the decomp has not named is vanilla:item_<number>.
std::string VanillaId(int item) {
    struct Entry {
        int              number;
        std::string_view name;
    };

    static constexpr std::array kIds = std::to_array<Entry>({
#include "item/item_ids.inc"
    });
    const auto found = std::ranges::find(kIds, item, &Entry::number);
    return found != kIds.end() ? std::format("vanilla:{}", found->name) : std::format("vanilla:item_{}", item);
}

// The traits a bag item's row gives it.
void ItemTraits(Def &def, const ITEM_DATA &data) {
    if ((data.kind_flags & ITEMKINDF_CONSUMABLE) != 0) {
        def.With(Consumable{.heals_hp = (data.use_flags & ITEMUSE_HEAL_HP) != 0,
                            .restores_water = (data.use_flags & ITEMUSE_DRINK) != 0,
                            .grants_status = (data.use_flags & ITEMUSE_STATUS) != 0,
                            .volume = data.vol,
                            .volume_range = data.vol_range});
    }
    if ((data.kind_flags & ITEMKINDF_THROWABLE) != 0) {
        def.With(Throwable{});
    }
    if (data.stack_kind == ITEM_STACK_MULTI || data.stack_kind == ITEM_STACK_SINGLE) {
        def.With(QuickSlot{.stack = data.stack_kind == ITEM_STACK_MULTI ? Stack::Multi : Stack::Single});
    }
    if (data.sort_key == ITEM_SORT_FISH) {
        def.With(Fish{});
    } else if (data.sort_key == ITEM_SORT_KEY_ITEM) {
        def.With(KeyItem{});
    } else if (data.sort_key == ITEM_SORT_QUEST) {
        def.With(QuestItem{});
    }
}

// A vanilla item as the tables hold it now.
Def VanillaDef(int item) {
    const COM_ITEM_INFO    &info = ComItemInfo[CommonIndex(item)];
    const ITEM_MONEY_ENTRY &price = PriceList[CommonIndex(item)];
    Def                     def{.id = VanillaId(item), .number = item};
    def.With(Sellable{.buy = price.buy_price, .sell = price.sell_price});
    if (info.kind == ITEMKIND_ITEM && info.index >= 0 && std::cmp_less(info.index, std::size(ITEM_LIST))) {
        ItemTraits(def, ITEM_LIST[info.index]);
    } else if (info.kind == ITEMKIND_ATTACH && info.index >= 0 && std::cmp_less(info.index, std::size(AttachList))) {
        const ATTACH_DATA &data = AttachList[info.index];
        Attachment         attachment{.attack = data.attack, .endurance = data.endurance, .speed = data.speed, .magic = data.magic};
        std::ranges::copy(data.elem, attachment.elements.begin());
        std::ranges::copy(data.vs_monster, attachment.vs_monster.begin());
        def.With(attachment);
    } else if (info.kind == ITEMKIND_WEAPON && info.index >= 0 && std::cmp_less(info.index, std::size(WeaponList))) {
        const WEAPON_DATA &data = WeaponList[info.index];
        def.With(Weapon{.owner = data.owner,
                        .durability = data.durability,
                        .attack = data.attack,
                        .endurance = data.endurance,
                        .speed = data.speed,
                        .magic = data.magic,
                        .attack_max = data.attack_max,
                        .magic_max = data.magic_max,
                        .holes = data.hole_num});
    }
    if (const auto bait = std::ranges::find(esa_info, item, &EsaInfo::item_no); bait != esa_info.end()) {
        def.With(Bait{.radius = bait->radius});
    }
    // Retail's rod is a rod with the stats that change nothing.
    if (item == ITEM_FISHING_ROD) {
        def.With(Rod{});
    }
    return def;
}

/**
 * A custom bag item, from its own document, gameplay/items/custom/<namespace>.<name>.json.
 */
struct Custom {
    std::string                     id;
    COM_ITEM_INFO                   common{};
    ITEM_DATA                       data{};
    ITEM_MONEY_ENTRY                price{};
    std::string                     model; /**< Empty for none. */
    std::map<std::string, ItemText> text;  /**< By language file, en_gb and so on. */
    std::optional<Bait>             bait;
    std::optional<Rod>              rod;
    State                           state; /**< A new copy's state; empty for none. */
    int                             state_version = 0;
    bool                            orphan = false; /**< Stands for a loaded save's item with no definition. */
    std::optional<WEAPON_DATA>      weapon;         /**< A custom weapon's row (gameplay/items/weapons/); none for a bag item. */
    int                             base = -1;      /**< A custom weapon's vanilla base: its owner, model, motions and rules. */
    Json                            builds;         /**< A custom weapon's build-up links: builds_from and builds_into as written. */
    WeaponTraits                    traits;         /**< A custom weapon's: its base's with its document's over them. */
    std::optional<ATTACH_DATA>      attachment;     /**< A custom attachment's row (gameplay/items/attachments/); none otherwise. */
    int                             roll = -1;      /**< The stat (0 attack to 3 magic) a custom attachment rolls 1 to 3 into; -1 for none. */
    std::string                     file;           /**< Where it was read, for what the build-up chart reports. */
    std::string                     icon;           /**< A pack's picture for its icon (a path the packs hold); empty for a cell of the game's. */
    std::array<std::string, 3>      pack_model;     /**< A weapon's or attachment's own model by ModelUse (pack glTF paths); empty for the base's. */
};

/**
 * The custom items, in number order from kCustomFirst, then the orphans.
 */
std::vector<Custom> customs;

const Custom *CustomAt(int number) {
    number = Definition(number);
    if (number < kCustomFirst || number - kCustomFirst >= static_cast<int>(customs.size())) {
        return nullptr;
    }
    return &customs[static_cast<std::size_t>(number - kCustomFirst)];
}

constexpr const char *kOrphanName = "item.orphan.name";
constexpr const char *kOrphanNameText = "Unknown item";
constexpr const char *kOrphanDescription = "item.orphan.description";
constexpr const char *kOrphanDescriptionText = "From a mod that isn't loaded.";

/**
 * CustomMessage's codes by language file, item number and whether it is a name.
 */
std::map<std::tuple<std::string, int, bool>, std::vector<s16>> messages;

// A field of a custom item's row, 0 when the document leaves it out.
void PutOptional(unsigned char *row, const Field &field, const Json &document, std::string_view where) {
    const auto found = document.find(field.name);
    if (found != document.end()) {
        Put(row + field.offset, field, *found, std::format("{} {}", where, field.name));
    }
}

// Names a custom item document's fields this version does not read, which would otherwise be
// ignored without a word (a field renamed since the document was written).
void ReportUnknown(std::string_view file, const Json &document) {
    std::set<std::string> unknown;
    for (const auto &[key, value] : document.items()) {
        const bool known = key == "schema_version" || key == "kind" || key == "id" || key == "icon" || key == "model" ||
                           key == "text" || key == "bait" || key == "rod" || key == "state" || key == "state_version" ||
                           std::ranges::any_of(kItemFields, [&key](const Field &field) { return key == field.name; }) ||
                           std::ranges::any_of(kPriceFields, [&key](const Field &field) { return key == field.name; });
        if (!known) {
            unknown.insert(key);
        }
    }
    if (const auto bait = document.find("bait"); bait != document.end() && bait->is_object()) {
        for (const auto &[key, value] : bait->items()) {
            if (key != "radius" && key != "lure" && key != "default_affinity") {
                unknown.insert("bait." + key);
            }
        }
    }
    if (const auto rod = document.find("rod"); rod != document.end() && rod->is_object()) {
        for (const auto &[key, value] : rod->items()) {
            if (key != "heft" && key != "control" && key != "spring" && key != "balance" && key != "lure") {
                unknown.insert("rod." + key);
            }
        }
    }
    if (!unknown.empty()) {
        std::string names;
        for (const std::string &name : unknown) {
            names += names.empty() ? name : ", " + name;
        }
        native_config::Report(std::format("gameplay/items/custom/{}", file), "fields this version does not read: " + names);
    }
}

// A document's icon picture: a path in the packs, PNG or KTX2 (the highest-priority pack's file, as every pack file is).
std::string ParseIconPicture(const Json &icon) {
    const std::string &path = icon.get_ref<const std::string &>();
    const std::string  folded = vfs::FoldKey(path);
    if (!folded.ends_with(".png") && !folded.ends_with(".ktx2")) {
        throw std::runtime_error(std::format("icon {} is not a .png or .ktx2 picture", path));
    }
    if (datapacks::Find(path).empty()) {
        throw std::runtime_error(std::format("icon {} is in no pack", path));
    }
    return path;
}

// A document's own model: a pack glTF for every place, or one a place ({"held", "menu", "pickup"}), drawn on its base's model's frames.
std::array<std::string, 3> ParsePackModel(const Json &model, std::span<const std::string_view> places, std::set<std::string> &unknown) {
    const auto path = [](const Json &value) {
        if (!value.is_string()) {
            throw std::runtime_error("model must be a pack's .glb or .gltf path");
        }
        const std::string &file = value.get_ref<const std::string &>();
        const std::string  folded = vfs::FoldKey(file);
        if (!folded.ends_with(".glb") && !folded.ends_with(".gltf")) {
            throw std::runtime_error(std::format("model {} is not a .glb or .gltf", file));
        }
        if (datapacks::Find(file).empty()) {
            throw std::runtime_error(std::format("model {} is in no pack", file));
        }
        return file;
    };
    static constexpr std::array<std::string_view, 3> kPlaces = {"held", "menu", "pickup"};
    std::array<std::string, 3>                         models;
    if (model.is_string()) {
        const std::string file = path(model);
        for (const std::string_view place : places) {
            models[static_cast<std::size_t>(std::ranges::find(kPlaces, place) - kPlaces.begin())] = file;
        }
        return models;
    }
    if (!model.is_object()) {
        throw std::runtime_error("model must be a pack's glTF path, or one for each place");
    }
    for (const auto &[place, value] : model.items()) {
        if (std::ranges::find(places, place) == places.end()) {
            unknown.insert("model." + place);
            continue;
        }
        models[static_cast<std::size_t>(std::ranges::find(kPlaces, place) - kPlaces.begin())] = path(value);
    }
    return models;
}

// A custom item's or weapon's id, checked against the file it is in: namespace.name.json.
std::string ParseId(std::string_view file, const Json &document) {
    const Json &id = native_config::At(document, "id");
    if (!id.is_string() || !ValidId(id.get_ref<const std::string &>())) {
        throw std::runtime_error("id must be namespace:name in lower-case letters, digits and underscores");
    }
    std::string value = id.get<std::string>();
    if (value.starts_with("vanilla:")) {
        throw std::runtime_error("the vanilla namespace is retail's items");
    }
    std::string expected = value;
    std::ranges::replace(expected, ':', '.');
    if (vfs::FoldKey(file) != vfs::FoldKey(expected + ".json")) {
        throw std::runtime_error(std::format("an item with id {} belongs in {}.json", value, expected));
    }
    return value;
}

// A custom item's or weapon's name and description by language.
std::map<std::string, ItemText> ParseText(const Json &document) {
    const Json &text = native_config::At(document, "text");
    if (!text.is_object() || text.empty()) {
        throw std::runtime_error("text must give the item's name and description in at least one language");
    }
    std::map<std::string, ItemText> parsed;
    for (const auto &[language, entry] : text.items()) {
        const Json &name = native_config::At(entry, "name");
        const Json &description = native_config::At(entry, "description");
        if (!name.is_string() || !description.is_string()) {
            throw std::runtime_error(std::format("text {}: name and description must be strings", language));
        }
        parsed[language] = {.name = name.get<std::string>(), .description = description.get<std::string>()};
    }
    return parsed;
}

Custom ParseCustom(std::string_view file, const Json &document) {
    Custom custom;
    custom.id = ParseId(file, document);
    for (const Field &field : kItemFields) {
        PutOptional(reinterpret_cast<unsigned char *>(&custom.data), field, document, custom.id);
    }
    for (const Field &field : kPriceFields) {
        PutOptional(reinterpret_cast<unsigned char *>(&custom.price), field, document, custom.id);
    }
    custom.common.kind = ITEMKIND_ITEM;
    custom.common.index = -1;
    custom.common.icon_index = -1;
    if (const auto icon = document.find("icon"); icon != document.end() && icon->is_string()) {
        custom.icon = ParseIconPicture(*icon);
        // Drawn where the game draws an icon at all (a cell number of 0 or more), the picture in place of the cell.
        custom.common.icon_index = 0;
    } else if (icon != document.end()) {
        const int value = native_config::Int(document, "icon");
        if (value < -1 || value > std::numeric_limits<s16>::max()) {
            throw std::runtime_error("icon must be a retail icon number, or -1 for none");
        }
        custom.common.icon_index = static_cast<s16>(value);
    }
    if (const auto model = document.find("model"); model != document.end() && !model->is_null()) {
        if (!model->is_string() || model->get_ref<const std::string &>().empty() || !ValidModel(model->get_ref<const std::string &>())) {
            throw std::runtime_error("model must be lower-case letters, digits and underscores");
        }
        custom.model = model->get<std::string>();
    }
    custom.text = ParseText(document);
    if (const auto bait = document.find("bait"); bait != document.end()) {
        custom.bait = Bait{.radius = native_config::Float(native_config::At(*bait, "radius"))};
        if (!(custom.bait->radius > 0.0f)) {
            throw std::runtime_error("bait radius must be above 0");
        }
        if (bait->contains("lure")) {
            if (!(*bait)["lure"].is_boolean()) {
                throw std::runtime_error("bait lure must be true or false");
            }
            custom.bait->lure = (*bait)["lure"].get<bool>();
        }
        if (bait->contains("default_affinity")) {
            // A fish takes the bait at half its liking a check, so 2 is the most that means anything.
            custom.bait->default_affinity = native_config::Float(native_config::At(*bait, "default_affinity"));
            if (custom.bait->default_affinity < 0.0f || custom.bait->default_affinity > 2.0f) {
                throw std::runtime_error("bait default_affinity must be from 0 to 2");
            }
        }
    }
    if (const auto rod = document.find("rod"); rod != document.end()) {
        if (!rod->is_object()) {
            throw std::runtime_error("rod must hold its stats: heft, control, spring, balance, lure");
        }
        Rod stats;
        for (const auto &[key, field] : std::initializer_list<std::pair<const char *, float Rod::*>>{
                 {"heft",    &Rod::heft   },
                 {"control", &Rod::control},
                 {"spring",  &Rod::spring },
                 {"balance", &Rod::balance},
                 {"lure",    &Rod::lure   }
        }) {
            if (rod->contains(key)) {
                stats.*field = native_config::Float((*rod)[key]);
                if (stats.*field < 0.0f || stats.*field > 100.0f) {
                    throw std::runtime_error(std::format("rod {} must be from 0 to 100", key));
                }
            }
        }
        custom.rod = stats;
    }
    if (const auto state = document.find("state"); state != document.end()) {
        if (!state->is_object()) {
            throw std::runtime_error("state must map each name a copy keeps to the number it starts with");
        }
        for (const auto &[name, value] : state->items()) {
            if (!value.is_number()) {
                throw std::runtime_error(std::format("state {} must be a number", name));
            }
            custom.state[name] = value.get<double>();
        }
        custom.state_version = native_config::Int(document, "state_version");
        if (custom.state_version < 0) {
            throw std::runtime_error("state_version must be 0 or more");
        }
    }
    ReportUnknown(file, document);
    return custom;
}

// A vanilla weapon's number by its id, or -1; a number retail leaves unnamed is a blank row, no weapon.
int VanillaWeaponNumber(std::string_view id) {
    for (int number = ITEM_WEAPON_START; number < ITEM_WEAPON_END; number++) {
        if (VanillaId(number) == id && id != std::format("vanilla:item_{}", number)) {
            return number;
        }
    }
    return -1;
}

// A whole number from min to max, the field named for what is reported.
int Ranged(const Json &object, const char *key, int lowest, int highest, std::string_view where) {
    const int value = native_config::Int(object, key);
    if (value < lowest || value > highest) {
        throw std::runtime_error(std::format("{} {} is {}, outside {} to {}", where, key, value, lowest, highest));
    }
    return value;
}

// An object's members, each one of the names given, into the row's values; names it doesn't hold are reported.
template <std::size_t N>
void ParseNamed(const Json &document, const char *key, const std::array<std::string_view, N> &names, std::span<s16> values,
                std::set<std::string> &unknown) {
    const auto found = document.find(key);
    if (found == document.end()) {
        return;
    }
    if (!found->is_object()) {
        throw std::runtime_error(std::format("{} is not an object", key));
    }
    for (const auto &[name, value] : found->items()) {
        const auto at = std::ranges::find(names, name);
        if (at == names.end()) {
            unknown.insert(std::format("{}.{}", key, name));
            continue;
        }
        // A held weapon keeps them in a byte (WEAPON_HAVE).
        values[static_cast<std::size_t>(at - names.begin())] = static_cast<s16>(Ranged(*found, name.c_str(), 0, 127, key));
    }
}

// The abilities a document lists by name, refused when it names an opposed pair.
int ParseAbilities(const Json &abilities) {
    if (!abilities.is_array()) {
        throw std::runtime_error("abilities must list abilities by name");
    }
    int flags = 0;
    for (const Json &name : abilities) {
        const auto ability =
            name.is_string() ? std::ranges::find(kWeaponAbilities, name.get_ref<const std::string &>(), &WeaponAbility::name) : kWeaponAbilities.end();
        if (ability == kWeaponAbilities.end()) {
            throw std::runtime_error(std::format("{} is not an ability", name.dump()));
        }
        flags |= ability->flag;
    }
    if (CheckWeaponOptionStatus(flags) != flags) {
        throw std::runtime_error("abilities names an opposed pair, which cancel each other");
    }
    return flags;
}

// Retail's special weapons, by number: what each vanilla weapon's traits are.
WeaponTraits VanillaTraits(int number) {
    WeaponTraits traits;
    // Osmond's guns: their firing and shot effect (Get_Main_EffectPtr); every other weapon fires held, effect 0.
    struct Gun {
        int number, fire, effect;
    };
    static constexpr std::array<Gun, 8> kGuns = {{
        {ITEM_WEAPON_JACKAL, 0, 3},
        {ITEM_WEAPON_BLESSING_GUN, 2, 0},
        {ITEM_WEAPON_SKUNK, 2, 0},
        {ITEM_WEAPON_G_CRUSHER, 0, 4},
        {ITEM_WEAPON_HEXA_BLASTER, 1, 1},
        {ITEM_WEAPON_STAR_BREAKER, 0, 5},
        {ITEM_WEAPON_SUPERNOVA, 1, 2},
        {ITEM_WEAPON_SNAIL, 1, 2},
    }};
    if (const auto gun = std::ranges::find(kGuns, number, &Gun::number); gun != kGuns.end()) {
        traits.gun_fire = gun->fire;
        traits.gun_effect = gun->effect;
    }
    // Every Ruby weapon and four of Osmond's guns (EnableWeaponElemNone, MayGoWithoutElement).
    traits.needs_element = WeaponOwner(number) == CHARA_RUBY || number == ITEM_WEAPON_BLESSING_GUN || number == ITEM_WEAPON_SKUNK ||
                           number == ITEM_WEAPON_HEXA_BLASTER || number == ITEM_WEAPON_SUPERNOVA;
    traits.talks = number == ITEM_WEAPON_STEVE || number == ITEM_WEAPON_SUPER_STEVE;
    if (number == ITEM_WEAPON_STEVE) {
        traits.unique_instead = ITEM_WEAPON_BONE_SLINGSHOT;
    }
    traits.last_stand = number == ITEM_WEAPON_LAMB_S_SWORD;
    if (number == ITEM_WEAPON_SERPENT_SWORD) {
        traits.sealed_until_flag = 0x30;
    }
    traits.clears_mardan_count = number == ITEM_WEAPON_MARDAN_EINS || number == ITEM_WEAPON_MARDAN_TWEI;
    static constexpr std::array kLastForms = {ITEM_WEAPON_ARISE_MARDAN,    ITEM_WEAPON_7THHEAVEN,      ITEM_WEAPON_SWORD_OF_ZEUS,
                                              ITEM_WEAPON_CHRONICLE_SWORD, ITEM_WEAPON_SUPER_STEVE,    ITEM_WEAPON_ANGE_GEAR,
                                              ITEM_WEAPON_TALL_HAMMER,     ITEM_WEAPON_INFERNO,        ITEM_WEAPON_MOBIUS_RING,
                                              ITEM_WEAPON_SECRET_ARMLET,   ITEM_WEAPON_HERCULES_WRATH, ITEM_WEAPON_BABEL_S_SPEAR,
                                              ITEM_WEAPON_STAR_BREAKER,    ITEM_WEAPON_SUPERNOVA};
    traits.last_form = std::ranges::contains(kLastForms, number);
    return traits;
}

// A custom weapon document's traits over its base's.
void ParseTraits(const Json &document, int owner, WeaponTraits &traits, std::set<std::string> &unknown) {
    const auto found = document.find("traits");
    if (found == document.end()) {
        return;
    }
    if (!found->is_object()) {
        throw std::runtime_error("traits is not an object");
    }
    const auto flag = [](const Json &value, const std::string &name) {
        if (!value.is_boolean()) {
            throw std::runtime_error(std::format("traits.{} is not true or false", name));
        }
        return value.get<bool>();
    };
    for (const auto &[key, value] : found->items()) {
        if (key == "gun") {
            if (!value.is_object()) {
                throw std::runtime_error("traits.gun is not an object");
            }
            for (const auto &[part, setting] : value.items()) {
                if (part == "fire") {
                    static constexpr std::array<std::string_view, 3> kFire = {"held", "charged", "alternate"};
                    const auto fire = setting.is_string() ? std::ranges::find(kFire, setting.get_ref<const std::string &>()) : kFire.end();
                    if (fire == kFire.end()) {
                        throw std::runtime_error(R"(traits.gun.fire is not "held", "charged" or "alternate")");
                    }
                    traits.gun_fire = static_cast<int>(fire - kFire.begin());
                } else if (part == "effect") {
                    traits.gun_effect = Ranged(value, "effect", 0, 5, "traits.gun");
                } else {
                    unknown.insert("traits.gun." + part);
                }
            }
        } else if (key == "unique") {
            if (value.is_null()) {
                traits.unique_instead = -1;
                continue;
            }
            const Json &instead = native_config::At(value, "instead");
            traits.unique_instead = instead.is_string() ? VanillaWeaponNumber(instead.get_ref<const std::string &>()) : -1;
            if (traits.unique_instead < 0 || WeaponOwner(traits.unique_instead) != owner || WeaponModelIndex(traits.unique_instead) < 1) {
                throw std::runtime_error("traits.unique.instead must be a vanilla weapon of the same character's, not a broken one");
            }
            for (const auto &[part, setting] : value.items()) {
                if (part != "instead") {
                    unknown.insert("traits.unique." + part);
                }
            }
        } else if (key == "sealed_until_flag") {
            traits.sealed_until_flag = value.is_null() ? -1 : Ranged(*found, "sealed_until_flag", 0, 8191, "traits");
        } else if (key == "needs_element" || key == "talks" || key == "last_stand" || key == "clears_mardan_count" || key == "last_form") {
            bool &setting = key == "needs_element" ? traits.needs_element
                          : key == "talks"         ? traits.talks
                          : key == "last_stand"    ? traits.last_stand
                          : key == "last_form"     ? traits.last_form
                                                   : traits.clears_mardan_count;
            setting = flag(value, key);
        } else {
            unknown.insert("traits." + key);
        }
    }
}

/**
 * A custom weapon, from its own document, gameplay/items/weapons/<namespace>.<name>.json: its base's row with what the
 * document states over it (docs/ITEM_FRAMEWORK.md, "Custom weapons").
 */
Custom ParseCustomWeapon(std::string_view file, const Json &document) {
    Custom custom;
    custom.id = ParseId(file, document);
    const Json &base = native_config::At(document, "base");
    if (!base.is_string()) {
        throw std::runtime_error("base must be a vanilla weapon's id");
    }
    custom.base = VanillaWeaponNumber(base.get_ref<const std::string &>());
    if (custom.base < 0) {
        throw std::runtime_error(std::format("base {} is not a vanilla weapon", base.get<std::string>()));
    }
    if (WeaponModelIndex(custom.base) < 1) {
        throw std::runtime_error(std::format("base {} is a broken weapon", base.get<std::string>()));
    }
    WEAPON_DATA row = WeaponList[custom.base - ITEM_WEAPON_START];
    // The base's build-up targets are the base's: a custom weapon states its own links.
    row.buildup_mask0 = 0;
    row.buildup_mask1 = 0;

    std::set<std::string> unknown;
    for (const auto &[key, value] : document.items()) {
        static constexpr std::array kKnown = {"schema_version", "kind", "id", "base", "stats", "max", "holes", "elements",
                                              "families", "exp", "text", "builds_from", "builds_into",
                                              "abilities", "traits", "icon", "model"};
        if (std::ranges::find(kKnown, key) == kKnown.end()) {
            unknown.insert(key);
        }
    }
    if (const auto stats = document.find("stats"); stats != document.end()) {
        if (!stats->is_object()) {
            throw std::runtime_error("stats is not an object");
        }
        for (const auto &[name, value] : stats->items()) {
            static constexpr std::array<std::pair<std::string_view, s16 WEAPON_DATA::*>, 5> kStats = {{
                {"attack", &WEAPON_DATA::attack},
                {"endurance", &WEAPON_DATA::endurance},
                {"speed", &WEAPON_DATA::speed},
                {"magic", &WEAPON_DATA::magic},
                {"durability", &WEAPON_DATA::durability},
            }};
            const auto stat = std::ranges::find(kStats, name, &std::pair<std::string_view, s16 WEAPON_DATA::*>::first);
            if (stat == kStats.end()) {
                unknown.insert("stats." + name);
                continue;
            }
            row.*(stat->second) = static_cast<s16>(Ranged(*stats, name.c_str(), 0, 999, "stats"));
        }
    }
    if (const auto max = document.find("max"); max != document.end()) {
        if (!max->is_object()) {
            throw std::runtime_error("max is not an object");
        }
        for (const auto &[name, value] : max->items()) {
            if (name == "attack" || name == "magic") {
                (name == "attack" ? row.attack_max : row.magic_max) = static_cast<s16>(Ranged(*max, name.c_str(), 0, 999, "max"));
            } else {
                unknown.insert("max." + name);
            }
        }
    }
    if (const auto holes = document.find("holes"); holes != document.end()) {
        if (!holes->is_array() || holes->size() > std::size(row.hole)) {
            throw std::runtime_error(std::format("holes must list up to {} holes' kinds", std::size(row.hole)));
        }
        std::ranges::fill(row.hole, 0);
        for (std::size_t hole = 0; hole < holes->size(); hole++) {
            const Json &kind = (*holes)[hole];
            // The kinds retail's weapons have.
            if (!kind.is_number_integer() || (kind != 1 && kind != 2)) {
                throw std::runtime_error("a hole's kind is 1 or 2");
            }
            row.hole[hole] = static_cast<s8>(kind.get<int>());
        }
        row.hole_num = static_cast<u8>(holes->size());
    }
    ParseNamed(document, "elements", kWeaponElements, std::span<s16>(row.elem), unknown);
    ParseNamed(document, "families", kMonsterFamilies, std::span<s16>(row.vs_monster), unknown);
    if (const auto exp = document.find("exp"); exp != document.end()) {
        if (!exp->is_object()) {
            throw std::runtime_error("exp is not an object");
        }
        for (const auto &[name, value] : exp->items()) {
            if (name == "base" || name == "per_level") {
                (name == "base" ? row.exp_base : row.exp_per_level) = static_cast<s16>(Ranged(*exp, name.c_str(), 0, 32767, "exp"));
            } else {
                unknown.insert("exp." + name);
            }
        }
    }
    if (const auto abilities = document.find("abilities"); abilities != document.end()) {
        // Its own abilities in place of its base's; an empty list for none.
        row.flags = static_cast<s16>(ParseAbilities(*abilities));
    }
    for (const char *key : {"builds_from", "builds_into"}) {
        if (const auto links = document.find(key); links != document.end()) {
            if (!links->is_array()) {
                throw std::runtime_error(std::format("{} must list links", key));
            }
            custom.builds[key] = *links;
        }
    }
    custom.traits = VanillaTraits(custom.base);
    ParseTraits(document, WeaponOwner(custom.base), custom.traits, unknown);
    if (const auto model = document.find("model"); model != document.end()) {
        static constexpr std::array<std::string_view, 3> kWeaponPlaces = {"held", "menu", "pickup"};
        custom.pack_model = ParsePackModel(*model, kWeaponPlaces, unknown);
    }
    if (const auto icon = document.find("icon"); icon != document.end()) {
        if (!icon->is_string()) {
            throw std::runtime_error("icon must be a picture's path in the pack");
        }
        custom.icon = ParseIconPicture(*icon);
    }
    custom.text = ParseText(document);
    custom.weapon = row;
    custom.common.kind = ITEMKIND_WEAPON;
    custom.common.index = -1;
    custom.common.icon_index = ComItemInfo[CommonIndex(custom.base)].icon_index;
    custom.price = PriceList[CommonIndex(custom.base)];
    if (!unknown.empty()) {
        std::string names;
        for (const std::string &name : unknown) {
            names += names.empty() ? name : ", " + name;
        }
        native_config::Report(std::format("gameplay/items/weapons/{}", file), "fields this version does not read: " + names);
    }
    return custom;
}

// A vanilla attachment's number by its id, or -1: one retail names, not the synthesis sphere (whose values come from a weapon).
int VanillaAttachmentNumber(std::string_view id) {
    for (int number = ITEM_ATTACH_START; number < ITEM_ATTACH_START + static_cast<int>(std::size(AttachList)); number++) {
        if (VanillaId(number) == id && id != std::format("vanilla:item_{}", number) && number != ITEM_ATTACH_SYNTHESIS_SPHERE) {
            return number;
        }
    }
    return -1;
}

/**
 * A custom attachment, from its own document, gameplay/items/attachments/<namespace>.<name>.json: its base's row with what the
 * document states over it (docs/ITEM_FRAMEWORK.md, "Custom attachments").
 */
Custom ParseCustomAttachment(std::string_view file, const Json &document) {
    Custom custom;
    custom.id = ParseId(file, document);
    const Json &base = native_config::At(document, "base");
    if (!base.is_string()) {
        throw std::runtime_error("base must be a vanilla attachment's id");
    }
    custom.base = VanillaAttachmentNumber(base.get_ref<const std::string &>());
    if (custom.base < 0) {
        throw std::runtime_error(std::format("base {} is not a vanilla attachment (nor the synthesis sphere)", base.get<std::string>()));
    }
    ATTACH_DATA row = AttachList[custom.base - ITEM_ATTACH_START];
    std::set<std::string> unknown;
    for (const auto &[key, value] : document.items()) {
        static constexpr std::array kKnown = {"schema_version", "kind",      "id",   "base", "stats", "elements", "families",
                                              "roll",           "abilities", "text", "icon", "model"};
        if (std::ranges::find(kKnown, key) == kKnown.end()) {
            unknown.insert(key);
        }
    }
    if (const auto stats = document.find("stats"); stats != document.end()) {
        if (!stats->is_object()) {
            throw std::runtime_error("stats is not an object");
        }
        for (const auto &[name, value] : stats->items()) {
            static constexpr std::array<std::pair<std::string_view, s16 ATTACH_DATA::*>, 4> kStats = {{
                {"attack", &ATTACH_DATA::attack},
                {"endurance", &ATTACH_DATA::endurance},
                {"speed", &ATTACH_DATA::speed},
                {"magic", &ATTACH_DATA::magic},
            }};
            const auto stat = std::ranges::find(kStats, name, &std::pair<std::string_view, s16 ATTACH_DATA::*>::first);
            if (stat == kStats.end()) {
                unknown.insert("stats." + name);
                continue;
            }
            row.*(stat->second) = static_cast<s16>(Ranged(*stats, name.c_str(), 0, 999, "stats"));
        }
    }
    const auto named = [&](const char *key, const auto &names, std::span<u8> values) {
        const auto found = document.find(key);
        if (found == document.end()) {
            return;
        }
        if (!found->is_object()) {
            throw std::runtime_error(std::format("{} is not an object", key));
        }
        for (const auto &[name, value] : found->items()) {
            const auto at = std::ranges::find(names, name);
            if (at == names.end()) {
                unknown.insert(std::format("{}.{}", key, name));
                continue;
            }
            // A held attachment keeps them in a signed byte (ATTACH_LIST), and sums stop at 99.
            values[static_cast<std::size_t>(at - names.begin())] = static_cast<u8>(Ranged(*found, name.c_str(), 0, 99, key));
        }
    };
    named("elements", kWeaponElements, std::span<u8>(row.elem));
    named("families", kMonsterFamilies, std::span<u8>(row.vs_monster));
    if (const auto roll = document.find("roll"); roll != document.end() && !roll->is_null()) {
        static constexpr std::array<std::string_view, 4> kRolled = {"attack", "endurance", "speed", "magic"};
        const auto stat = roll->is_string() ? std::ranges::find(kRolled, roll->get_ref<const std::string &>()) : kRolled.end();
        if (stat == kRolled.end()) {
            throw std::runtime_error(R"(roll is not "attack", "endurance", "speed" or "magic")");
        }
        custom.roll = static_cast<int>(stat - kRolled.begin());
    } else if (!document.contains("roll") && custom.base >= ITEM_ATTACH_ATTACK && custom.base <= ITEM_ATTACH_MAGICAL_POWER) {
        // A stat attachment's base rolls into its own stat unless the document says otherwise.
        custom.roll = custom.base - ITEM_ATTACH_ATTACK;
    }
    if (custom.roll >= 0) {
        // The rolled 1 to 3 is the stat's whole value, as on retail's stat attachments: what shows over the icon and in help. A
        // document stating one too is refused; a base's own value in it (a gem's) is left out.
        static constexpr std::array<std::string_view, 4> kRolledName = {"attack", "endurance", "speed", "magic"};
        static constexpr std::array<s16 ATTACH_DATA::*, 4> kRolledStat = {&ATTACH_DATA::attack, &ATTACH_DATA::endurance,
                                                                         &ATTACH_DATA::speed, &ATTACH_DATA::magic};
        const auto  stats = document.find("stats");
        const auto &name = kRolledName[static_cast<std::size_t>(custom.roll)];
        if (stats != document.end() && stats->contains(name) && (*stats)[std::string(name)] != 0) {
            throw std::runtime_error("a stat it rolls into can't have a stated value too");
        }
        row.*kRolledStat[static_cast<std::size_t>(custom.roll)] = 0;
    }
    row.sphere_flags = 0;
    if (const auto abilities = document.find("abilities"); abilities != document.end()) {
        row.sphere_flags = static_cast<s16>(ParseAbilities(*abilities));
    }
    if (const auto icon = document.find("icon"); icon != document.end()) {
        if (!icon->is_string()) {
            throw std::runtime_error("icon must be a picture's path in the pack");
        }
        custom.icon = ParseIconPicture(*icon);
    }
    if (const auto model = document.find("model"); model != document.end()) {
        // An attachment is only ever seen in a chest.
        static constexpr std::array<std::string_view, 1> kAttachmentPlaces = {"pickup"};
        custom.pack_model = ParsePackModel(*model, kAttachmentPlaces, unknown);
    }
    custom.text = ParseText(document);
    custom.attachment = row;
    // Its base's pickup model: a chest puts an item without one aside for a Peridot.
    if (const char *model = ITEM_NAME_TBL_NEW[CommonIndex(custom.base)]; model != nullptr) {
        custom.model = model;
    }
    custom.common = ComItemInfo[CommonIndex(custom.base)];
    custom.common.index = -1;
    custom.price = PriceList[CommonIndex(custom.base)];
    if (!unknown.empty()) {
        std::string names;
        for (const std::string &name : unknown) {
            names += names.empty() ? name : ", " + name;
        }
        native_config::Report(std::format("gameplay/items/attachments/{}", file), "fields this version does not read: " + names);
    }
    return custom;
}

// The documents directly in a folder under gameplay/items/, in the packs and the data, each named file once.
std::vector<std::string> DocumentsIn(std::string_view folder) {
    std::map<std::string, std::string> files;
    for (const std::string &name : datapacks::Members(std::format("gameplay/items/{}", folder))) {
        files.try_emplace(vfs::FoldKey(name), name);
    }
    if (data::DataReadIndexed()) {
        const std::string prefix = std::format("gameplay/items/{}/", folder);
        for (const std::string &path : data::DataReadListFiles()) {
            if (path.size() <= prefix.size() || vfs::FoldKey(path.substr(0, prefix.size())) != vfs::FoldKey(prefix)) {
                continue;
            }
            const std::string name = path.substr(prefix.size());
            if (name.find('/') == std::string::npos) {
                files.try_emplace(vfs::FoldKey(name), name);
            }
        }
    }
    std::vector<std::string> names;
    for (const std::string &name : std::views::values(files)) {
        names.push_back(name);
    }
    return names;
}

// Reads the custom items from the packs and the data, each named file once, giving them numbers in ID order.
void LoadCustom() {
    customs.clear();
    std::map<std::string, Custom> by_id;
    for (const std::string &name : DocumentsIn("custom")) {
        native_config::Read(std::format("items/custom/{}", name), "item", [&](const Json &document) {
            Custom            custom = ParseCustom(name, document);
            const std::string custom_id = custom.id;
            custom.file = std::format("gameplay/items/custom/{}", name);
            by_id.insert_or_assign(custom_id, std::move(custom));
        });
    }
    for (const std::string &name : DocumentsIn("weapons")) {
        native_config::Read(std::format("items/weapons/{}", name), "weapon", [&](const Json &document) {
            Custom custom = ParseCustomWeapon(name, document);
            custom.file = std::format("gameplay/items/weapons/{}", name);
            if (by_id.contains(custom.id)) {
                throw std::runtime_error(std::format("{} is a custom item too; the weapon is left out", custom.id));
            }
            const std::string custom_id = custom.id;
            by_id.insert_or_assign(custom_id, std::move(custom));
        });
    }
    for (const std::string &name : DocumentsIn("attachments")) {
        native_config::Read(std::format("items/attachments/{}", name), "attachment", [&](const Json &document) {
            Custom custom = ParseCustomAttachment(name, document);
            custom.file = std::format("gameplay/items/attachments/{}", name);
            if (by_id.contains(custom.id)) {
                throw std::runtime_error(std::format("{} is a custom item or weapon too; the attachment is left out", custom.id));
            }
            const std::string custom_id = custom.id;
            by_id.insert_or_assign(custom_id, std::move(custom));
        });
    }
    for (auto &[id, custom] : by_id) {
        if (kCustomFirst + static_cast<int>(customs.size()) >= kCustomEnd) {
            native_config::Report("gameplay/items/custom", std::format("more custom items than there are numbers; {} and after left out", id));
            break;
        }
        custom.common.msg = static_cast<s16>(kCustomFirst + static_cast<int>(customs.size()));
        if (custom.attachment) {
            // The game copies the row into a held attachment whole, its number with it.
            custom.attachment->item_no = custom.common.msg;
        }
        customs.push_back(std::move(custom));
    }
}

Def CustomDef(int number, const Custom &custom) {
    Def def{.id = custom.id, .number = number, .state = custom.state, .state_version = custom.state_version};
    def.With(Sellable{.buy = custom.price.buy_price, .sell = custom.price.sell_price});
    if (custom.attachment) {
        const ATTACH_DATA &data = *custom.attachment;
        Attachment         attachment{.attack = data.attack, .endurance = data.endurance, .speed = data.speed, .magic = data.magic};
        std::ranges::copy(data.elem, attachment.elements.begin());
        std::ranges::copy(data.vs_monster, attachment.vs_monster.begin());
        def.With(attachment);
        return def;
    }
    if (custom.weapon) {
        const WEAPON_DATA &data = *custom.weapon;
        def.With(Weapon{.owner = data.owner,
                        .durability = data.durability,
                        .attack = data.attack,
                        .endurance = data.endurance,
                        .speed = data.speed,
                        .magic = data.magic,
                        .attack_max = data.attack_max,
                        .magic_max = data.magic_max,
                        .holes = data.hole_num});
        return def;
    }
    ItemTraits(def, custom.data);
    if (custom.bait) {
        def.With(*custom.bait);
    }
    if (custom.rod) {
        def.With(*custom.rod);
    }
    return def;
}

} // namespace

namespace {

// What the game can't take from a weapon's row, set back as compiled and reported: holes moved or added, under the
// attachments saves keep in them (a hole may change its kind).
void CheckWeapons() {
    for (std::size_t index = 0; index < std::size(WeaponList); index++) {
        WEAPON_DATA       &weapon = WeaponList[index];
        const WEAPON_DATA &compiled = Original().weapons[index];
        const std::string  id = VanillaItemId(ITEM_WEAPON_START + static_cast<int>(index));
        if (!std::ranges::equal(weapon.hole, compiled.hole, [](s8 a, s8 b) { return (a != 0) == (b != 0); })) {
            std::ranges::copy(compiled.hole, weapon.hole);
            native_config::Report("gameplay/items/weapons.json", std::format("{}: a hole may change its kind, not be moved or added; set back", id));
        }
    }
}

} // namespace

void Load() {
    for (const Table &table : Tables()) {
        std::optional<Parsed> parsed;
        native_config::Read(table.path, table.kind, [&](const Json &document) { parsed = Parse(table, document); });
        Fill(table, parsed ? &*parsed : nullptr);
        if (parsed && !parsed->unknown.empty()) {
            std::string names;
            for (const std::string &name : parsed->unknown) {
                names += names.empty() ? name : ", " + name;
            }
            native_config::Report(std::format("gameplay/{}", table.path), "fields this version does not read: " + names);
        }
        ApplyPatches(table);
    }
    CheckWeapons();
    LoadCustom();
    messages.clear();
    Clear();
    auto       keys = LoadDungeonKeys();
    const auto with_key = [&keys](Def def) {
        if (const auto found = keys.find(def.id); found != keys.end()) {
            def.With(found->second);
            keys.erase(found);
        }
        return def;
    };
    for (const Row &row : EveryItem()) {
        Register(with_key(VanillaDef(row.item)));
    }
    for (std::size_t index = 0; index < customs.size(); index++) {
        Register(with_key(CustomDef(kCustomFirst + static_cast<int>(index), customs[index])));
    }
    for (const auto &[id, key] : keys) {
        native_config::Report("gameplay/items/dungeon_keys.json", std::format("no loaded item is {}; left out", id));
    }
    RebindCopies();
    LoadBuildUp();
    RegisterSaveChunk();
    RegisterWeaponSaveChunk();
    RegisterAttachmentSaveChunk();
}

int OrphanNumber(std::string_view id) {
    for (const Custom &custom : customs) {
        if (custom.orphan && custom.id == id) {
            return custom.common.msg;
        }
    }
    const int number = kCustomFirst + static_cast<int>(customs.size());
    if (number >= kCustomEnd || !ValidId(id) || Find(id) != nullptr) {
        return -1;
    }
    Custom orphan{.id = std::string(id), .orphan = true};
    orphan.common.kind = ITEMKIND_ITEM;
    orphan.common.index = -1;
    orphan.common.icon_index = -1;
    orphan.common.msg = static_cast<s16>(number);
    customs.push_back(std::move(orphan));
    // Registered without traits: nothing reads it as bait, sellable or anything else.
    Register(Def{.id = std::string(id), .number = number});
    return number;
}

int OrphanWeaponNumber(std::string_view id, int base) {
    for (const Custom &custom : customs) {
        if (custom.orphan && custom.id == id) {
            return custom.weapon ? kCustomFirst + static_cast<int>(&custom - customs.data()) : -1;
        }
    }
    const int number = kCustomFirst + static_cast<int>(customs.size());
    if (number >= kCustomEnd || !ValidId(id) || Find(id) != nullptr || WeaponOwner(base) < 0 || base >= kCustomFirst) {
        return -1;
    }
    // Its base in all but its id: the base's row, icon and message, so it shows the base's name from the game's own files.
    Custom orphan{.id = std::string(id), .orphan = true};
    orphan.weapon = WeaponList[base - ITEM_WEAPON_START];
    orphan.weapon->buildup_mask0 = 0;
    orphan.weapon->buildup_mask1 = 0;
    orphan.base = base;
    orphan.traits = VanillaTraits(base);
    orphan.common = ComItemInfo[CommonIndex(base)];
    orphan.common.index = -1;
    orphan.price = PriceList[CommonIndex(base)];
    customs.push_back(orphan);
    Register(CustomDef(number, customs.back()));
    return number;
}

std::string VanillaItemId(int number) {
    return VanillaId(number);
}

bool IsOrphan(int number) {
    const Custom *custom = CustomAt(number);
    return custom != nullptr && custom->orphan;
}

void DropOrphans() {
    while (!customs.empty() && customs.back().orphan) {
        Unregister(customs.back().id);
        customs.pop_back();
    }
    RebindCopies();
}

namespace {

// Where each character's run of weapon numbers starts (their broken weapon), and where the last ends.
constexpr std::array<int, 7> kWeaponRuns = {ITEM_WEAPON_DAGGER_BROKEN,     ITEM_WEAPON_WOODENSLINGSHOT_BROKEN, ITEM_WEAPON_MALLET_BROKEN,
                                            ITEM_WEAPON_GOLD_RING_BROKEN,  ITEM_WEAPON_FIGHTING_STICK_BROKEN,  ITEM_WEAPON_MACHINE_GUN_BROKEN,
                                            ITEM_WEAPON_END};

} // namespace

int WeaponOwner(int number) {
    number = WeaponBase(number);
    for (std::size_t chara = 0; chara + 1 < kWeaponRuns.size(); chara++) {
        if (number >= kWeaponRuns[chara] && number < kWeaponRuns[chara + 1]) {
            return static_cast<int>(chara);
        }
    }
    return -1;
}

int WeaponModelIndex(int number) {
    number = WeaponBase(number);
    const int owner = WeaponOwner(number);
    return owner >= 0 ? number - kWeaponRuns[static_cast<std::size_t>(owner)] : -1;
}

COM_ITEM_INFO *CustomCommonInfo(int number) {
    const Custom *custom = CustomAt(number);
    return custom != nullptr ? const_cast<COM_ITEM_INFO *>(&custom->common) : nullptr;
}

ITEM_DATA *CustomItemData(int number) {
    const Custom *custom = CustomAt(number);
    return custom != nullptr && !custom->weapon && !custom->attachment ? const_cast<ITEM_DATA *>(&custom->data) : nullptr;
}

WEAPON_DATA *CustomWeaponData(int number) {
    const Custom *custom = CustomAt(number);
    return custom != nullptr && custom->weapon ? const_cast<WEAPON_DATA *>(&*custom->weapon) : nullptr;
}

const WeaponTraits &TraitsOf(int number) {
    static const WeaponTraits kNone;
    static const std::vector<WeaponTraits> kVanilla = [] {
        std::vector<WeaponTraits> traits;
        for (int weapon = ITEM_WEAPON_START; weapon < ITEM_WEAPON_END; weapon++) {
            traits.push_back(VanillaTraits(weapon));
        }
        return traits;
    }();
    if (number >= ITEM_WEAPON_START && number < ITEM_WEAPON_END) {
        return kVanilla[static_cast<std::size_t>(number - ITEM_WEAPON_START)];
    }
    const Custom *custom = number >= kCustomFirst ? CustomAt(number) : nullptr;
    return custom != nullptr && custom->weapon ? custom->traits : kNone;
}

const std::string &PackModelOf(int number, ModelUse use) {
    static const std::string kNone;
    const Custom            *custom = number >= kCustomFirst ? CustomAt(number) : nullptr;
    return custom != nullptr && !custom->orphan ? custom->pack_model[static_cast<std::size_t>(use)] : kNone;
}

const std::string &CustomIconPicture(int number) {
    static const std::string kNone;
    const Custom            *custom = number >= kCustomFirst ? CustomAt(number) : nullptr;
    return custom != nullptr && !custom->orphan ? custom->icon : kNone;
}

ATTACH_DATA *CustomAttachData(int number) {
    const Custom *custom = CustomAt(number);
    return custom != nullptr && custom->attachment ? const_cast<ATTACH_DATA *>(&*custom->attachment) : nullptr;
}

int AttachmentBase(int number) {
    if (number < kCustomFirst) {
        return number;
    }
    const Custom *custom = CustomAt(number);
    return custom != nullptr && custom->attachment ? custom->base : -1;
}

int AttachmentRoll(int number) {
    if (number >= ITEM_ATTACH_ATTACK && number <= ITEM_ATTACH_MAGICAL_POWER) {
        return number - ITEM_ATTACH_ATTACK;
    }
    const Custom *custom = number >= kCustomFirst ? CustomAt(number) : nullptr;
    return custom != nullptr && custom->attachment ? custom->roll : -1;
}

int OrphanAttachmentNumber(std::string_view id, int base) {
    for (const Custom &custom : customs) {
        if (custom.orphan && custom.id == id) {
            return custom.attachment ? kCustomFirst + static_cast<int>(&custom - customs.data()) : -1;
        }
    }
    const int number = kCustomFirst + static_cast<int>(customs.size());
    if (number >= kCustomEnd || !ValidId(id) || Find(id) != nullptr || KindOf(base) != Kind::Attachment || base >= kCustomFirst ||
        base - ITEM_ATTACH_START >= static_cast<int>(std::size(AttachList))) {
        return -1;
    }
    // Its base in all but its id: the base's row, icon and message, so it shows the base's name from the game's own files.
    Custom orphan{.id = std::string(id), .orphan = true};
    orphan.attachment = AttachList[base - ITEM_ATTACH_START];
    orphan.attachment->item_no = static_cast<s16>(number);
    orphan.base = base;
    orphan.roll = AttachmentRoll(base);
    if (const char *model = ITEM_NAME_TBL_NEW[CommonIndex(base)]; model != nullptr) {
        orphan.model = model;
    }
    orphan.common = ComItemInfo[CommonIndex(base)];
    orphan.common.index = -1;
    orphan.price = PriceList[CommonIndex(base)];
    customs.push_back(orphan);
    Register(CustomDef(number, customs.back()));
    return number;
}

int WeaponBase(int number) {
    if (number < kCustomFirst) {
        return number;
    }
    const Custom *custom = CustomAt(number);
    return custom != nullptr && custom->weapon ? custom->base : -1;
}

std::vector<CustomWeaponLinks> CustomWeaponBuilds() {
    std::vector<CustomWeaponLinks> links;
    for (std::size_t index = 0; index < customs.size(); index++) {
        const Custom &custom = customs[index];
        if (custom.weapon && !custom.orphan && !custom.builds.is_null()) {
            links.push_back({.id = custom.id, .file = custom.file, .builds = custom.builds.dump()});
        }
    }
    return links;
}

const ITEM_MONEY_ENTRY *CustomPrice(int number) {
    const Custom *custom = CustomAt(number);
    return custom != nullptr ? &custom->price : nullptr;
}

const char *CustomModel(int number) {
    const Custom *custom = CustomAt(number);
    return custom != nullptr && !custom->model.empty() ? custom->model.c_str() : nullptr;
}

Kind KindOf(int number) {
    number = Definition(number);
    if (number >= kCustomFirst) {
        const Custom *custom = CustomAt(number);
        return custom == nullptr ? Kind::None : custom->weapon ? Kind::Weapon : custom->attachment ? Kind::Attachment : Kind::Item;
    }
    if (number >= ITEM_WEAPON_START) {
        return Kind::Weapon;
    }
    if (number >= ITEM_DUNGEON_START) {
        return Kind::Item;
    }
    return number >= ITEM_ATTACH_START ? Kind::Attachment : Kind::None;
}

void ReclaimHeldCopies() {
    if (SaveData == nullptr) {
        return;
    }
    std::set<int>    held;
    const ITEM_PACK &pack = SaveData->GetDngStatus()->item_pack;
    held.insert(std::begin(pack.item), std::end(pack.item));
    held.insert(std::begin(pack.quick_item_slot), std::end(pack.quick_item_slot));
    const CStockItem &stock = *SaveData->GetStockItem();
    held.insert(std::begin(stock.dungeon_items), std::end(stock.dungeon_items));
    ReclaimCopies([&](int handle) { return held.contains(handle); });
}

const char *ModelName(int number) {
    if (number >= kCustomFirst) {
        return CustomModel(number);
    }
    if (number < ITEM_ATTACH_START || number - ITEM_ATTACH_START >= static_cast<int>(std::size(ITEM_NAME_TBL_NEW))) {
        return nullptr;
    }
    return ITEM_NAME_TBL_NEW[number - ITEM_ATTACH_START];
}

const ItemText *CustomText(int number, std::string_view language) {
    const Custom *custom = CustomAt(number);
    if (custom == nullptr) {
        return nullptr;
    }
    if (custom->orphan) {
        // By language, as CustomMessage caches what this returns.
        static std::map<std::string, ItemText, std::less<>> orphan;
        auto [text, made] = orphan.try_emplace(std::string(language));
        if (made) {
            text->second = {.name = localize::LocalizeText(kOrphanName, kOrphanNameText),
                            .description = localize::LocalizeText(kOrphanDescription, kOrphanDescriptionText)};
        }
        return &text->second;
    }
    for (const std::string_view wanted : {language, std::string_view("en_gb"), std::string_view("en_us")}) {
        if (const auto found = custom->text.find(std::string(wanted)); found != custom->text.end()) {
            return &found->second;
        }
    }
    return &custom->text.begin()->second;
}

int OrphanBaseMessage(int id, bool system) {
    const int     offset = system ? 100 : 500;
    const Custom *custom = CustomAt(Definition(id - offset));
    if (custom == nullptr || !custom->orphan || custom->base < 0) {
        return -1;
    }
    return ComItemInfo[CommonIndex(custom->base)].msg + offset;
}

short *CustomMessage(int id, bool system) {
    const std::string language = localize::LocalizeLanguageFile();
    const int         number = Definition(id - (system ? 100 : 500));
    const ItemText   *text = CustomText(number, language);
    if (text == nullptr) {
        return nullptr;
    }
    // By the item, not the id: a handle's id names another item once the handle is reused.
    auto [codes, made] = messages.try_emplace(std::tuple(language, number, system));
    if (made) {
        text::GameTextEncode(system ? text->name : text->description, codes->second);
        // The game reads whole quadwords off a message's end, as it does off a file's.
        codes->second.resize((codes->second.size() + 7) & ~std::size_t{7}, game::MES_CODE_END);
    }
    return codes->second.data();
}

std::vector<std::pair<std::string, std::string>> Strings() {
    return {
        {kOrphanName,        kOrphanNameText       },
        {kOrphanDescription, kOrphanDescriptionText},
    };
}

bool Export(const std::filesystem::path &directory) {
    if (!ExportDungeonKeys(directory)) {
        return false;
    }
    for (const Table &table : Tables()) {
        const std::filesystem::path file = directory / "gameplay" / table.path;
        std::error_code             error;
        std::filesystem::create_directories(file.parent_path(), error);
        std::ofstream stream(file, std::ios::binary | std::ios::trunc);
        stream << Document(table).dump(2) << '\n';
        if (error || !stream) {
            std::println(stderr, "cannot write {}", PathsDisplay(file));
            return false;
        }
    }
    return true;
}

} // namespace dc::item
