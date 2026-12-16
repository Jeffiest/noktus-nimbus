"""Writes schema/*.schema.json, vanilla.json and vscode-settings.json from the game's source.

    python tools/datapacks/build_schemas.py [--check] [--local]

The source is read from this checkout: the vanilla item IDs from port/include/game/itemdata.hpp and
port/src/item/item_ids.inc, the table rows and the fields a document cannot change from port/gameplay/.
Everything else here was read off the readers by hand; each description names the reader function it came
from, so check a reader's diff when it changes.

--check writes nothing and fails when a file is not what this would write. --local prints a json.schemas
block for VS Code that points at schema/ on disk instead of the repository on GitHub.

Each schema is written whole, with the shared pieces copied into its own $defs, so an editor needs no
network and no cross-file references to use it.
"""

import argparse
import copy
import json
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
PORT = HERE.parents[1] / "port"
# Each schema's $id: where it is on the main branch, so an editor can fetch it without this checkout.
BASE = "https://raw.githubusercontent.com/SirFancyBacon/noktus-nimbus/main/tools/datapacks/schema/"
LANGUAGES = ["ja_jp", "en_us", "en_gb", "fr_fr", "de_de", "it_it", "es_es"]  # localize.cpp kLanguageFiles
CHARACTERS = ["toan", "xiao", "goro", "ruby", "ungaga", "osmond"]  # quest/documents.cpp kCharacters
GEORAMA_TOWNS = ["norune", "matataki", "queens", "muska_lacka", "yellow_drops", "dark_heaven_castle"]  # georama/tables.cpp
GEORAMA_DUNGEONS = ["divine_beast_cave", "wise_owl_forest", "shipwreck", "sun_and_moon_temple", "moon_sea", "gallery_of_time"]
# The IDs documents name dungeons and towns by (port/src/world/ids.cpp); the bare names and the numbers of earlier
# documents still read (world::Dungeon, world::Town).
DUNGEON_NAMES = GEORAMA_DUNGEONS + ["demon_shaft"]
DUNGEON_IDS = ["vanilla:" + name for name in DUNGEON_NAMES]
TOWN_IDS = ["vanilla:" + name for name in GEORAMA_TOWNS]
ATLA_FLOORS = [15, 17, 18, 18, 15, 25]  # game/dungeonparts.cpp MaxFloorTbl, AtraFloorCount
PLACES = ["vanilla:norune", "vanilla:matataki_1", "vanilla:matataki_2", "vanilla:queens", "vanilla:muska_lacka"]  # fishing/host.cpp PlacesDocument


def read_json(path):
    with open(path, encoding="utf-8") as stream:
        return json.load(stream)


# ---- vanilla data, from the checkout ----

def vanilla():
    header = (PORT / "include/game/itemdata.hpp").read_text(encoding="utf-8")
    values = {name: int(value, 0) for name, value in re.findall(r"(ITEM_\w+)\s*=\s*(-?\w+)", re.search(r"enum Item \{(.*?)\};", header, re.S).group(1))}
    names = {}
    for enumerator, name in re.findall(r'\{(ITEM_\w+),\s*"(\w+)"\}', (PORT / "src/item/item_ids.inc").read_text(encoding="utf-8")):
        names.setdefault(values[enumerator], name)
    gameplay = PORT / "gameplay"
    common = read_json(gameplay / "items/item_common.json")["records"]
    ids = {row["item_no"]: f"vanilla:{names[row['item_no']]}" if row["item_no"] in names else f"vanilla:item_{row['item_no']}" for row in common}
    tables = {}
    for kind, rows in [("item_common", "records"), ("items", "items"), ("attachments", "attachments"), ("weapons", "weapons"), ("bait", "bait"), ("prices", "prices")]:
        tables[kind] = [row["item_no"] for row in read_json(gameplay / f"items/{kind}.json")[rows]]
    weapons = read_json(gameplay / "items/weapons.json")["weapons"]
    fish = read_json(gameplay / "fishing/fish.json")["fish"]
    names_block = re.search(r"kNames = \{(.*?)\};", (PORT / "src/enemies/species.cpp").read_text(encoding="utf-8"), re.S).group(1)
    monsters = ["vanilla:" + name for name in re.findall(r'"(\w+)"', names_block)]
    floors = read_json(gameplay / "enemies/floors.json")["dungeons"]
    # A weapon's character is the run its number falls in (item::WeaponOwner, kWeaponRuns: each run starts at the
    # character's broken weapon); its place in the run is item::WeaponModelIndex, 0 broken and 1 starting.
    runs = [values[name] for name in ("ITEM_WEAPON_DAGGER_BROKEN", "ITEM_WEAPON_WOODENSLINGSHOT_BROKEN", "ITEM_WEAPON_MALLET_BROKEN",
                                      "ITEM_WEAPON_GOLD_RING_BROKEN", "ITEM_WEAPON_FIGHTING_STICK_BROKEN", "ITEM_WEAPON_MACHINE_GUN_BROKEN",
                                      "ITEM_WEAPON_END")]
    weapons_by_id = {}
    for number in range(values["ITEM_WEAPON_START"], values["ITEM_WEAPON_END"]):
        if number in names:  # a number retail leaves unnamed is a blank row (item::VanillaWeaponNumber)
            owner = next(chara for chara in range(6) if runs[chara] <= number < runs[chara + 1])
            weapons_by_id[ids[number]] = {"owner": owner, "place": number - runs[owner]}
    # item::VanillaAttachmentNumber: a named attachment, not the synthesis sphere.
    sphere = values["ITEM_ATTACH_SYNTHESIS_SPHERE"]
    attachments = [ids[n] for n in tables["attachments"] if n in names and n != sphere]
    stat_attachments = {ids[n]: n - values["ITEM_ATTACH_ATTACK"] for n in range(values["ITEM_ATTACH_ATTACK"], values["ITEM_ATTACH_MAGICAL_POWER"] + 1)}
    return {
        "source": "written by build_schemas.py from port/gameplay and port/src/item/item_ids.inc",
        "items": {str(number): item for number, item in sorted(ids.items())},
        "tables": tables,
        "models": [row["item_no"] for row in common if "model" in row],
        "fixed": {
            "item_common": {str(row["item_no"]): {"kind": row["kind"], "index": row["index"]} for row in common},
            "weapons": {str(row["item_no"]): {"owner": row["owner"], "hole_num": row["hole_num"]} for row in weapons},
        },
        # What item::CheckWeapons (item/host.cpp) holds a weapons row to: where its holes are.
        "weapon_holes": {str(row["item_no"]): [1 if hole else 0 for hole in row["hole"]] for row in weapons},
        # Each named vanilla weapon's character (0 Toan to 5 Osmond) and place in that character's run (0 broken, 1 starting).
        "weapons": weapons_by_id,
        "attachments": attachments,
        # The stat attachments, each with the stat (0 attack to 3 magic) a custom one on it rolls into by default.
        "stat_attachments": stat_attachments,
        "baits": [ids[number] for number in tables["bait"]],
        "species": [row["id"] for row in fish],
        "places": PLACES,
        "fish_kinds": len(fish),
        "prizes": len(read_json(gameplay / "fishing/prizes.json")["prizes"]),
        "monsters": monsters,
        # The IDs documents name dungeons and towns by, in the game's numbering (world/ids.cpp).
        "dungeons": DUNGEON_IDS,
        "towns": TOWN_IDS,
        # Each dungeon's floor count, in the game's numbering, whichever way the document names it.
        "enemy_floors": [next(len(row["floors"]) for row in floors if row["dungeon"] in (ident, ident.removeprefix("vanilla:"), number))
                         for number, ident in enumerate(DUNGEON_IDS)],
    }


V = vanilla()
ITEM_IDS = list(V["items"].values())


# ---- shared pieces ----

def integer(bits, signed, what=""):
    low, high = (-(1 << (bits - 1)), (1 << (bits - 1)) - 1) if signed else (0, (1 << bits) - 1)
    schema = {"type": "integer", "minimum": low, "maximum": high}
    if what:
        schema["description"] = what
    return schema


INT32 = integer(32, True)


def place_ref(what, ids, description):
    """A dungeon or town: its ID, or, as documents before the IDs had it, its bare name or its number (world::Dungeon, world::Town)."""
    return {
        "description": f"{description}; the bare name or number earlier documents gave still reads.",
        "anyOf": [
            {"enum": ids},
            {"description": f"The {what}'s bare name, as earlier documents gave it.", "enum": [i[len("vanilla:"):] for i in ids]},
            {"description": f"The {what}'s number, as earlier documents gave it.", "type": "integer", "minimum": 0, "maximum": len(ids) - 1},
        ],
    }


def list_edit(items, description, most=None, least=None):
    """A list a patch changes (native_config::EditList): a list replaces it; an object adds to and takes from it."""
    whole = {"type": "array", "items": items}
    if most is not None:
        whole["maxItems"] = most
    if least is not None:
        whole["minItems"] = least
    return {
        "description": description + " Given as a list, it replaces the one before; as an object, \"remove\" takes away every copy of each entry it names, then \"add\" puts its entries at the end, so packs adding to one list all keep theirs (docs/DOCUMENTS.md, \"Patches\").",
        "anyOf": [
            whole,
            {"type": "object", "properties": {"add": {"type": "array", "items": items}, "remove": {"type": "array", "items": items}}, "additionalProperties": False},
        ],
    }

DEFS = {
    "schema_version_2": {
        "description": "The kind's schema version, 2 for every kind today (native_config::Kind, port/src/platform/native_config.hpp). A document of an older version is brought up to it as it is read; one of a later version is refused, saying so, and the next document is tried (docs/DOCUMENTS.md, \"Versions\").",
        "const": 2,
    },
    "namespaced_id": {
        "description": "namespace:name, each part lower-case letters, digits and underscores (item::ValidId, port/src/item/framework.cpp).",
        "type": "string",
        "pattern": "^[a-z0-9_]+:[a-z0-9_]+$",
    },
    "custom_id": {
        "description": "namespace:name in lower-case letters, digits and underscores, not in vanilla:, which is retail's (item::ParseCustom, fishing::ParseCustomSpecies).",
        "type": "string",
        "pattern": "^(?!vanilla:)[a-z0-9_]+:[a-z0-9_]+$",
    },
    "item_id": {
        "description": "An item's ID: a vanilla one (listed) or a custom item's, namespace:name (item::ValidId). Whether an item has it is checked by validate.py --check-ids.",
        "anyOf": [{"enum": ITEM_IDS}, {"$ref": "#/$defs/namespaced_id"}],
    },
    "species_id": {
        "description": "A fish species: vanilla:fish_0 to vanilla:fish_17, or a custom species' ID (fishing::FindSpecies).",
        "anyOf": [{"enum": V["species"]}, {"$ref": "#/$defs/namespaced_id"}],
    },
    "language": {
        "description": "A language file's name (localize.cpp kLanguageFiles). The reader takes any key and looks the current language up, then en_gb, then en_us, then the first given; the schema keeps to the seven the game has.",
        "enum": LANGUAGES,
    },
    "s8": integer(8, True),
    "u8": integer(8, False),
    "s16": integer(16, True),
    "u16": integer(16, False),
    "s32": integer(32, True),
    "u32": integer(32, False),
    "int32": INT32,
    "ticks": {"description": "A whole number of 60ths of a second, 1 to 100000 (fishing/stages.cpp Ticks).", "type": "integer", "minimum": 1, "maximum": 100000},
    "span": {
        "description": "The fewest and the most ticks, each 1 to 100000, the second not below the first (fishing/stages.cpp ParseSpan).",
        "type": "array",
        "prefixItems": [{"$ref": "#/$defs/ticks"}, {"$ref": "#/$defs/ticks"}],
        "minItems": 2,
        "maxItems": 2,
    },
    "chance": {"description": "A chance from 0 to 1 (fishing/stages.cpp Chance).", "type": "number", "minimum": 0, "maximum": 1},
    "pack_path": {
        "description": "A file's path in the packs, from a pack's root, with / between folders: not absolute, no .. (datapacks::Find; the game compares it ignoring case).",
        "type": "string",
        "pattern": "^(?![/\\\\])(?![A-Za-z]:)(?!(.*/)?\\.\\.(/|$))[^\\\\]+$",
    },
    "icon_picture": {
        "description": "A PNG or KTX2 picture in the packs: square, 32 pixels or 64, 128 or 256 (item::ParseIconPicture). The highest-priority pack holding the path gives it; a path no pack holds refuses the document, and a document in the data folder can't name one.",
        "allOf": [{"$ref": "#/$defs/pack_path"}, {"pattern": "\\.([pP][nN][gG]|[kK][tT][xX]2)$", "patternErrorMessage": "Should end in .png or .ktx2"}],
    },
    "model_file": {
        "description": "A glTF in the packs, .glb or .gltf, drawn on its base's model's frames (item::ParsePackModel, docs/ITEM_FRAMEWORK.md \"Custom models\"). A path no pack holds refuses the document.",
        "allOf": [{"$ref": "#/$defs/pack_path"}, {"pattern": "\\.([gG][lL][bB]|[gG][lL][tT][fF])$", "patternErrorMessage": "Should end in .glb or .gltf"}],
    },
    "town": place_ref("town", TOWN_IDS[:5], "A town with villagers by its ID (world::Town, quest/documents.cpp)"),
    "georama_town": place_ref("town", TOWN_IDS, "A town by its ID (world::Town, georama/tables.cpp)"),
    "dungeon": place_ref("dungeon", DUNGEON_IDS, "A dungeon by its ID (world::Dungeon)"),
    "atla_dungeon": place_ref("dungeon", DUNGEON_IDS[:6], "A dungeon that hands out Atla, by its ID (world::Dungeon, georama/tables.cpp)"),
}


def refs_in(node, found):
    if isinstance(node, dict):
        ref = node.get("$ref")
        if isinstance(ref, str) and ref.startswith("#/$defs/"):
            name = ref[len("#/$defs/"):]
            if name not in found:
                found.add(name)
                refs_in(SCHEMA_DEFS.get(name), found)
        for value in node.values():
            refs_in(value, found)
    elif isinstance(node, list):
        for value in node:
            refs_in(value, found)


SCHEMA_DEFS = {}


def pattern_messages(node):
    """VS Code shows patternErrorMessage in place of the bare regex; validate.py shows the description."""
    if isinstance(node, dict):
        if "pattern" in node and "description" in node:
            node.setdefault("patternErrorMessage", "Should be " + node["description"][0].lower() + node["description"][1:])
        for value in node.values():
            pattern_messages(value)
    elif isinstance(node, list):
        for value in node:
            pattern_messages(value)


def document(kind, title, description, body, defs=None, file_kind=None):
    """A schema: body's keys, and the $defs it uses copied in."""
    global SCHEMA_DEFS
    SCHEMA_DEFS = dict(DEFS)
    SCHEMA_DEFS.update(defs or {})
    schema = {"$schema": "https://json-schema.org/draft/2020-12/schema", "$id": f"{BASE}{file_kind or kind}.schema.json", "title": title, "description": description}
    schema.update(body)
    used = set()
    refs_in(schema, used)
    pattern_messages(schema)
    for name in used:
        pattern_messages(SCHEMA_DEFS[name])
    if used:
        schema["$defs"] = {name: copy.deepcopy(SCHEMA_DEFS[name]) for name in sorted(used)}
    return file_kind or kind, schema


def gameplay(kind, title, description, properties, required, defs=None, extra=None):
    body = {
        "type": "object",
        "properties": {"schema_version": {"$ref": "#/$defs/schema_version_2"}, "kind": {"description": f"Must be {kind} (native_config::Read, ReadEach).", "const": kind}, **properties},
        "required": ["schema_version", "kind", *required],
        "additionalProperties": False,
    }
    body.update(extra or {})
    return document(kind, title, description, body, defs)


SCHEMAS = []


def add(entry):
    SCHEMAS.append(entry)


# ---- item tables (port/src/item/host.cpp) ----

def field(schema, description=""):
    schema = copy.deepcopy(schema)
    if description:
        schema["description"] = description
    return schema


def array_of(element, count, description=""):
    return {"description": description, "type": "array", "items": element, "minItems": count, "maxItems": count}


S8, U8, S16, U16, S32, U32 = (integer(8, True), integer(8, False), integer(16, True), integer(16, False), integer(32, True), integer(32, False))
FLOAT = {"type": "number"}

COMMON_FIELDS = {
    "kind": field(S8, "0 attachment, 1 item, 2 weapon (COM_ITEM_INFO::kind, s8). Fixed: it decides where a save's copies sit, so a value other than the compiled one is refused (item::PutFields)."),
    "unk_01": field(U8, "Unknown (COM_ITEM_INFO::unk_01, a char, read as unsigned)."),
    "index": field(S16, "Row in the attachment, item or weapon list (COM_ITEM_INFO::index, s16). Fixed: a value other than the compiled one is refused (item::PutFields)."),
    "icon_index": field(S16, "Icon the menus draw, below zero for none (COM_ITEM_INFO::icon_index, s16)."),
    "msg": field(S16, "Message id of the item's name (COM_ITEM_INFO::msg, s16)."),
}
ITEM_FIELDS = {
    "sort_key": field(S16, "Menu sort group (ITEM_DATA::sort_key, s16): 0 none, 1 food, 2 throwing, 3 powder, 4 dungeon quest item (QuestItem trait), 5 story item (KeyItem), 6 goods, 7 fish (Fish), 8 rotten fish."),
    "unk_02": field(S16, "Unknown (ITEM_DATA::unk_02, s16)."),
    "use_flags": field(U32, "What using it does (ITEM_DATA::use_flags, u32): 0x20 grants a status, 0x40 heals HP, 0x80 restores water."),
    "kind_flags": field(S16, "Kind bits (ITEM_DATA::kind_flags, s16): 0x4 consumed on use (Consumable trait), 0x10 throwable (Throwable), 0x20 random properties."),
    "vol": field(S16, "Volume a fresh copy starts with (ITEM_DATA::vol, s16)."),
    "vol_range": field(S16, "Random range of the volume (ITEM_DATA::vol_range, s16)."),
    "unk_0E": field(S16, "Unknown (ITEM_DATA::unk_0E, s16)."),
    "stack_kind": field(S32, "Quick slots (ITEM_DATA::stack_kind, s32): 0 stacks, 1 sits alone, 2 never goes in one. 0 and 1 give the QuickSlot trait."),
}
ATTACH_FIELDS = {
    "sphere_weapon_no": field(S16, "Weapon a synthesis sphere was made from (ATTACH_DATA, s16)."),
    "sphere_flags": field(S16, "That weapon's special flags (s16)."),
    "sphere_level": field(S16, "That weapon's level (s16)."),
    "attack": field(S16, "Attack added (s16)."),
    "endurance": field(S16, "Endurance added (s16)."),
    "speed": field(S16, "Speed added (s16)."),
    "magic": field(S16, "Magic added (s16)."),
    "elem": array_of(U8, 5, "Fire, ice, thunder, wind, holy (ATTACH_DATA::elem, 5 x u8). item::PutFields needs exactly 5."),
    "vs_monster": array_of(U8, 10, "Monster effectiveness (ATTACH_DATA::vs_monster, 10 x u8). Exactly 10."),
    "unk_1F": field(U8, "Unknown (u8)."),
}
WEAPON_FIELDS = {
    "durability": field(S16, "Durability it starts with (WEAPON_DATA, s16)."),
    "attack": field(S16, "Attack it starts with (s16)."),
    "endurance": field(S16, "Endurance (s16)."),
    "speed": field(S16, "Speed (s16)."),
    "magic": field(S16, "Magic (s16)."),
    "owner": field(U8, "Character who owns it (u8). Fixed: a value other than the compiled one is refused (item::PutFields)."),
    "hole": array_of(S8, 6, "Attachment sockets (6 x s8). Exactly 6."),
    "hole_num": field(U8, "Number of sockets (u8). Fixed: a value other than the compiled one is refused."),
    "elem": array_of(S16, 5, "Fire, ice, thunder, wind, holy (5 x s16). Exactly 5."),
    "vs_monster": array_of(S16, 10, "Monster effectiveness (10 x s16). Exactly 10."),
    "exp_base": field(S16, "Base exp (s16)."),
    "exp_per_level": field(S16, "Exp per level-up (s16)."),
    "unk_34": field(S16, "Unknown (s16)."),
    "unk_36": field(S16, "Unknown (s16)."),
    "flags": field(S16, "Abilities, one WeaponFlag bit each (s16; item::kWeaponAbilities names them). Special behaviours are traits of the weapon's kind, not flags (item::TraitsOf)."),
    "unk_3A": field(S16, "Unknown (s16)."),
    "buildup_mask0": field(U32, "Places 2 to 20 in its owner's run it builds up into, one bit each (u32): vanilla's build-up links, in retail's order (item::BuildUpLinks). gameplay/items/buildup.patch.json changes single links over them."),
    "buildup_mask1": field(U32, "Places above 20, one bit each counted from 20 (u32)."),
    "attack_max": field(S16, "Max attack (s16)."),
    "magic_max": field(S16, "Max magic (s16)."),
    "chain_pos": field(S16, "Position in its owner's chain (s16)."),
    "unk_4A": field(S16, "Unknown (s16)."),
}
BAIT_FIELDS = {"radius": field({"type": "number"}, "Distance from which fish notice it (EsaInfo::radius, a float; item::Put needs a finite number).")}
PRICE_FIELDS = {
    "buy_price": field(S16, "What a shop charges (ITEM_MONEY_ENTRY::buy_price, s16)."),
    "sell_price": field(S16, "What a shop pays (s16)."),
}

TABLES = [
    ("item_common", "records", COMMON_FIELDS, "item_common.json", "ComItemInfo: each item's kind, row, icon and name message, with its model (ITEM_NAME_TBL_NEW)."),
    ("items", "items", ITEM_FIELDS, "items.json", "ITEM_LIST: bag items' properties."),
    ("attachments", "attachments", ATTACH_FIELDS, "attachments.json", "AttachList: attachments' stats."),
    ("weapons", "weapons", WEAPON_FIELDS, "weapons.json", "WeaponList: weapons' base stats."),
    ("bait", "bait", BAIT_FIELDS, "bait.json", "esa_info: each bait's radius."),
    ("prices", "prices", PRICE_FIELDS, "prices.json", "PriceList: buy and sell prices."),
]

MODEL = {
    "description": "The item's model file name in lower-case letters, digits and underscores (\"\" is retail's empty name), or null for none (item::ModelName, ValidModel). Only rows with a model entry (item numbers 81 to 255) may name one.",
    "anyOf": [{"type": "string", "pattern": "^[a-z0-9_]*$"}, {"type": "null"}],
}

for kind, rows, fields, path, what in TABLES:
    numbers = V["tables"][kind]
    for patch in (False, True):
        row_ids = [V["items"][str(n)] for n in numbers]
        row_props = {
            "id": {"description": "The item's ID, one this table holds; or name it by item_no, or both when they agree (item::RowsByItem refuses others and one listed twice).", "enum": row_ids},
            "item_no": {"description": f"The item's number, one this table holds ({len(numbers)} rows); or name it by id, or both when they agree.", "enum": numbers},
        }
        row_props.update(copy.deepcopy(fields))
        row = {"type": "object", "properties": row_props, "required": [] if patch else [*fields], "anyOf": [{"required": ["id"]}, {"required": ["item_no"]}],
               "additionalProperties": False}
        if kind == "item_common":
            row["properties"]["model"] = copy.deepcopy(MODEL)
            no_model = [n for n in numbers if n not in V["models"]]
            no_model_ids = [V["items"][str(n)] for n in no_model]
            model_ids = [V["items"][str(n)] for n in V["models"]]
            if patch:
                row["allOf"] = [{"if": {"anyOf": [{"properties": {"item_no": {"enum": no_model}}, "required": ["item_no"]}, {"properties": {"id": {"enum": no_model_ids}}, "required": ["id"]}]},
                                 "then": {"not": {"required": ["model"]}, "errorMessage": "This item has no model to name (item::ParsePatch)."}}]
            else:
                row["allOf"] = [{"if": {"anyOf": [{"properties": {"item_no": {"enum": V["models"]}}, "required": ["item_no"]}, {"properties": {"id": {"enum": model_ids}}, "required": ["id"]}]},
                                 "then": {"required": ["model"]}}]
        name = f"{kind}_patch" if patch else kind
        if patch:
            description = (
                f"gameplay/items/{path.replace('.json', '.patch.json')}: changes some rows of {path} ({what}) Each active pack's patch applies over the table "
                "as the full documents left it, the lowest priority's first, so a higher pack's field wins (item::ApplyPatches); two packs setting one field otherwise is said, a conflict in the mod report. A row names its item (id or item_no) and "
                "only the fields it changes. A field retail cannot hold, a fixed field, an item the table lacks or one listed twice refuses that pack's whole patch."
            )
            array = {"description": "The rows changed.", "type": "array", "items": row}
        else:
            description = (
                f"gameplay/items/{path}: {what} Read from the highest-priority pack down, then the data's own, then the compiled table (item::Load). "
                f"It must hold every one of the table's {len(numbers)} rows, each with every field (item::Parse); validate.py checks the rows are all there once each."
            )
            array = {"description": f"Every row, once each ({len(numbers)}).", "type": "array", "items": row, "minItems": len(numbers), "maxItems": len(numbers)}
        add(gameplay(name, f"Noktus {name}", description, {rows: array}, [rows]))

# ---- custom item (item::ParseCustom) ----

ITEM_TEXT = {
    "description": "The item's name and description by language file, at least one. Shown where the disc's messages have none; falls back to en_gb, en_us, then the first given (item::CustomText).",
    "type": "object",
    "propertyNames": {"$ref": "#/$defs/language"},
    "minProperties": 1,
    "additionalProperties": {
        "type": "object",
        "properties": {"name": {"type": "string"}, "description": {"type": "string", "description": "\\n breaks a line, as in the disc's text."}},
        "required": ["name", "description"],
        "additionalProperties": False,
    },
}
item_props = {"id": {"$ref": "#/$defs/custom_id", "description": "The item's ID. The file must be named for it, ':' as '.', case aside: chronicle:sea_rod is chronicle.sea_rod.json (item::ParseCustom)."}}
for key, value in {**ITEM_FIELDS, **PRICE_FIELDS}.items():
    value = copy.deepcopy(value)
    value["description"] += " 0 if left out (item::PutOptional)."
    value["default"] = 0
    item_props[key] = value
item_props.update({
    "icon": {
        "description": "A retail icon number, -1 for none (the default), or a picture in the packs (item::ParseCustom, docs/ITEM_FRAMEWORK.md \"Icon pictures\").",
        "anyOf": [{"type": "integer", "minimum": -1, "maximum": 32767}, {"$ref": "#/$defs/icon_picture"}],
        "default": -1,
    },
    "model": {"description": "A model in dun/item/main_data, lower-case letters, digits and underscores, not empty; null or left out for none.", "anyOf": [{"type": "string", "pattern": "^[a-z0-9_]+$"}, {"type": "null"}]},
    "text": ITEM_TEXT,
    "bait": {
        "description": "Makes the item a bait (the Bait trait; docs/FISHING_FRAMEWORK.md, \"Baits\").",
        "type": "object",
        "properties": {
            "radius": {"description": "Distance from which fish notice it, above 0.", "type": "number", "exclusiveMinimum": 0},
            "lure": {"description": "True for a lure: back to the bag after a catch, never lost. False if left out.", "type": "boolean", "default": False},
            "default_affinity": {"description": "How much a species that doesn't name it likes it, 0 to 2; 0 if left out.", "type": "number", "minimum": 0, "maximum": 2, "default": 0},
        },
        "required": ["radius"],
        "additionalProperties": False,
    },
    "rod": {
        "description": "Makes the item a fishing rod (the Rod trait), read by Enhanced fishing's stages. Each stat is 0 to 100; one left out is retail's rod's (item::ParseCustom).",
        "type": "object",
        "properties": {stat: {"type": "number", "minimum": 0, "maximum": 100} for stat in ("heft", "control", "spring", "balance", "lure")},
        "additionalProperties": False,
    },
    "state": {"description": "Names to the numbers a new copy starts with: each copy keeps state of its own (docs/ITEM_FRAMEWORK.md, \"Copies\"). Needs state_version.", "type": "object", "additionalProperties": {"type": "number"}},
    "state_version": {"description": "The version of state's keys, 0 or more. Required with state.", "type": "integer", "minimum": 0, "maximum": 2147483647},
})
add(gameplay(
    "item", "Noktus custom item",
    "gameplay/items/custom/<namespace>.<name>.json: a bag item of a pack's own (item::ParseCustom, port/src/item/host.cpp). Fields the reader does not know are reported and ignored.",
    item_props, ["id", "text"], extra={"dependentRequired": {"state": ["state_version"]}},
))

# ---- custom weapons and attachments, build-up (port/src/item/host.cpp, buildup.cpp; docs/ITEM_FRAMEWORK.md) ----

ELEMENTS = ["fire", "ice", "thunder", "wind", "holy"]  # item::kWeaponElements
FAMILIES = ["dragon", "undead", "marine", "rock", "plant", "beast", "sky", "metal", "mimic", "mage"]  # item::kMonsterFamilies
ABILITIES = ["money_up", "money_down", "quench", "thirst", "poison", "stop", "steal", "fragile", "durable", "drain", "heal", "critical", "abs_up"]  # item::kWeaponAbilities
WEAPON_IDS = sorted(V["weapons"])
# item::VanillaWeaponNumber, and not a broken one (WeaponModelIndex below 1).
WEAPON_BASES = [w for w in WEAPON_IDS if V["weapons"][w]["place"] >= 1]


def named_values(names, low, high, description):
    return {"description": description, "type": "object", "properties": {n: {"type": "integer", "minimum": low, "maximum": high} for n in names}, "additionalProperties": False}


NEEDS = {
    "description": "What the held weapon must have to build up (item::ParseNeeds). A value is the least it must have, a negative one the most of its size. A need left out is the target's own value, as retail's build-up asks, unless unstated is \"none\".",
    "type": "object",
    "properties": {
        "attack": {"type": "integer", "minimum": -32767, "maximum": 32767},
        "magic": {"type": "integer", "minimum": -32767, "maximum": 32767},
        **{n: {"type": "integer", "minimum": -127, "maximum": 127} for n in ELEMENTS + FAMILIES},
        "mardan_caught": {"description": "The Mardan Garayan caught, 0 to 10000 (retail's count, which building up from a weapon with the clears_mardan_count trait resets).", "type": "integer", "minimum": 0, "maximum": 10000},
        "unstated": {"description": "\"target\": a need left out is the target's value (the default for a new link); \"none\": only the needs stated count.", "enum": ["target", "none"]},
    },
    "additionalProperties": False,
}
BUILDUP_DEFS = {
    "weapon_id": {
        "description": "A weapon: a vanilla one (listed) or a custom weapon's ID. A link naming a weapon no loaded pack has is reported and left out; validate.py --check-ids checks it.",
        "anyOf": [{"enum": WEAPON_IDS}, {"$ref": "#/$defs/namespaced_id"}],
    },
    "needs": NEEDS,
}
REMOVE = {"description": "Takes the link away; a later pack stating it again brings it back with only what that pack says. A link to remove can't state needs (the patch is refused).", "type": "boolean"}
NO_NEEDS_WHEN_REMOVED = {"if": {"properties": {"remove": {"const": True}}, "required": ["remove"]}, "then": {"not": {"required": ["needs"]}, "errorMessage": "a link to remove can't state needs (item::ParsePatch refuses the whole patch)"}}
add(gameplay(
    "weapon_buildup_patch", "Noktus build-up patch",
    "gameplay/items/buildup.patch.json: adds, changes and removes build-up links (item::LoadBuildUp, port/src/item/buildup.cpp; docs/ITEM_FRAMEWORK.md \"Build-up\"). "
    "Each active pack's patch applies over vanilla's links and the custom weapons' own, the lowest priority's first. A link is known by its two weapons: "
    "a new one is added, one that exists changes only the needs given. A patch that can't be read (a link listed twice, a need out of range, a removed "
    "link with needs) is refused whole; a link naming an unknown weapon, another character's weapon, a weapon into itself, a broken weapon building up, a "
    "broken or starting target, or one that would close a loop is reported and left out.",
    {"links": {"type": "array", "items": {
        "type": "object",
        "properties": {
            "from": {"$ref": "#/$defs/weapon_id", "description": "The weapon built up from."},
            "into": {"$ref": "#/$defs/weapon_id", "description": "The weapon it becomes."},
            "needs": {"$ref": "#/$defs/needs"},
            "remove": REMOVE,
        },
        "required": ["from", "into"],
        "additionalProperties": False,
        "allOf": [NO_NEEDS_WHEN_REMOVED],
    }}},
    ["links"], BUILDUP_DEFS,
))

CUSTOM_ID = {"$ref": "#/$defs/custom_id", "description": "Its ID. The file must be named for it, ':' as '.', case aside; an ID a custom item (or, for an attachment, a custom weapon) already has is left out (item::LoadCustom)."}
ABILITY_LIST = {
    "description": "Abilities by name, in place of the base's ([] for none). An opposed pair (money_up and money_down, quench and thirst, fragile and durable, drain and heal) refuses the document (item::ParseAbilities); validate.py checks it.",
    "type": "array",
    "items": {"enum": ABILITIES},
}
link = {
    "type": "object",
    "properties": {"weapon": {"$ref": "#/$defs/weapon_id", "description": "The weapon at the link's other end."}, "needs": {"$ref": "#/$defs/needs"}, "remove": REMOVE},
    "required": ["weapon"],
    "additionalProperties": False,
    "allOf": [NO_NEEDS_WHEN_REMOVED],
}
add(gameplay(
    "weapon", "Noktus custom weapon",
    "gameplay/items/weapons/<namespace>.<name>.json: a weapon of a pack's own (item::ParseCustomWeapon, docs/ITEM_FRAMEWORK.md \"Custom weapons\"). "
    "It is its base in all it doesn't state: owner, model and motions, icon and price, traits, and every stat left out. A document that cannot be read is "
    "left out; a field this version doesn't read is reported.",
    {
        "id": CUSTOM_ID,
        "base": {"description": "A vanilla weapon, not a broken one (item::VanillaWeaponNumber, WeaponModelIndex).", "enum": WEAPON_BASES},
        "stats": named_values(["attack", "endurance", "speed", "magic", "durability"], 0, 999, "Its stats, 0 to 999; one left out is the base's."),
        "max": named_values(["attack", "magic"], 0, 999, "Its attack and magic ceilings, 0 to 999."),
        "holes": {"description": "Each hole's kind in order, 1 or 2, up to six; the base's holes when left out.", "type": "array", "maxItems": 6, "items": {"enum": [1, 2]}},
        "elements": named_values(ELEMENTS, 0, 127, "Element values by name, 0 to 127."),
        "families": named_values(FAMILIES, 0, 127, "Monster family values by name, 0 to 127."),
        "exp": named_values(["base", "per_level"], 0, 32767, "Experience: base and per_level, 0 to 32767."),
        "abilities": ABILITY_LIST,
        "builds_from": {"description": "Links into this weapon from others, taken after vanilla's and before the patches, which may change or remove them. A link that is not an object leaves out all the weapon's links.", "type": "array", "items": link},
        "builds_into": {"description": "Links from this weapon into others.", "type": "array", "items": link},
        "traits": {
            "description": "Changes to the base's traits (item::ParseTraits, docs/ITEM_FRAMEWORK.md \"Weapon traits\"). A trait left out is the base's.",
            "type": "object",
            "properties": {
                "gun": {"description": "How it fires and its shot effect (Osmond's guns).", "type": "object", "properties": {
                    "fire": {"description": "held (auto-fire), charged (a full gauge, emptied) or alternate (the other action).", "enum": ["held", "charged", "alternate"]},
                    "effect": {"description": "Which of six shot effects, 0 to 5.", "type": "integer", "minimum": 0, "maximum": 5},
                }, "additionalProperties": False},
                "needs_element": {"description": "Always has an element: the menus refuse none.", "type": "boolean"},
                "talks": {"description": "Now and then says something while locked on to a named monster.", "type": "boolean"},
                "unique": {"description": "A chest gives instead in its place when one is already owned; null for none.", "anyOf": [
                    {"type": "null"},
                    {"type": "object", "properties": {"instead": {"description": "A vanilla weapon of the same character's, not a broken one; validate.py checks the character.", "enum": WEAPON_BASES}}, "required": ["instead"], "additionalProperties": False},
                ]},
                "last_stand": {"description": "Attack, magic and their ceilings 1.5 times at a fifth of its durability or less.", "type": "boolean"},
                "sealed_until_flag": {"description": "Until this game flag (0 to 8191) is set: no wear, no kill experience, and it can't be levelled, scrapped, thrown away, charged or sold; null for none.", "anyOf": [{"type": "null"}, {"type": "integer", "minimum": 0, "maximum": 8191}]},
                "clears_mardan_count": {"description": "Building up from it resets the Mardan Garayan caught.", "type": "boolean"},
                "last_form": {"description": "Building up into it plays the final fanfare.", "type": "boolean"},
            },
            "additionalProperties": False,
        },
        "icon": {"$ref": "#/$defs/icon_picture", "description": "A picture of its own in place of its base's icon (a number is not taken here)."},
        "model": {
            "description": "A model of its own: one glTF for every place, or one a place; a place left out keeps its base's model. Export the base's model, keep its node names, and change the mesh.",
            "anyOf": [{"$ref": "#/$defs/model_file"}, {"type": "object", "properties": {
                "held": {"$ref": "#/$defs/model_file", "description": "In hand."},
                "menu": {"$ref": "#/$defs/model_file", "description": "In the weapon menus."},
                "pickup": {"$ref": "#/$defs/model_file", "description": "In a chest. For 37 of the 107 weapons the chest model has other frames than the one in hand, so one file can't fit both."},
            }, "additionalProperties": False}],
        },
        "text": ITEM_TEXT,
    },
    ["id", "base", "text"], BUILDUP_DEFS,
))
add(gameplay(
    "attachment", "Noktus custom attachment",
    "gameplay/items/attachments/<namespace>.<name>.json: an attachment of a pack's own (item::ParseCustomAttachment, docs/ITEM_FRAMEWORK.md \"Custom attachments\"). "
    "It is its base in all it doesn't state: sort kind, icon, price, pickup model, and every value left out. A document that cannot be read is left out; a "
    "field this version doesn't read is reported.",
    {
        "id": CUSTOM_ID,
        "base": {"description": "A vanilla attachment, not the synthesis sphere (item::VanillaAttachmentNumber).", "enum": V["attachments"]},
        "stats": named_values(["attack", "endurance", "speed", "magic"], 0, 999, "Stats it adds, 0 to 999. The stat it rolls into can't have a value here but 0; validate.py checks it."),
        "elements": named_values(ELEMENTS, 0, 99, "Element values by name, 0 to 99."),
        "families": named_values(FAMILIES, 0, 99, "Monster family values by name, 0 to 99."),
        "roll": {
            "description": "The stat a value of 1 to 3 is rolled into when it is obtained, or null for none. Left out, a stat attachment's base rolls into its own stat and others roll none.",
            "anyOf": [{"enum": ["attack", "endurance", "speed", "magic"]}, {"type": "null"}],
        },
        "abilities": {**ABILITY_LIST, "description": "Abilities by name: they count while it is attached and stay with the weapon at its level-up. An opposed pair refuses the document; validate.py checks it."},
        "icon": {"$ref": "#/$defs/icon_picture", "description": "A picture of its own in place of its base's icon (a number is not taken here)."},
        "model": {
            "description": "A model of its own in a chest (an attachment is seen only there): a glTF, or {\"pickup\": ...}.",
            "anyOf": [{"$ref": "#/$defs/model_file"}, {"type": "object", "properties": {"pickup": {"$ref": "#/$defs/model_file"}}, "additionalProperties": False}],
        },
        "text": ITEM_TEXT,
    },
    ["id", "base", "text"],
))

# ---- dungeon_keys (port/src/item/dungeon_keys.cpp) ----

add(gameplay(
    "dungeon_keys", "Noktus dungeon keys",
    "gameplay/items/dungeon_keys.json: the items each dungeon's floors take, as DungeonKey traits (item::LoadDungeonKeys). Each dungeon once; each item once in the whole document; an ID no loaded item has is reported and left out.",
    {"dungeons": {"type": "array", "items": {
        "type": "object",
        "properties": {
            "dungeon": {"$ref": "#/$defs/dungeon"},
            "locked_door": {"description": "Keys to the floors' locked room doors. Empty if left out.", "type": "array", "items": {"$ref": "#/$defs/item_id"}},
            "floor_exit": {"description": "Items that open the floors' exits. Empty if left out.", "type": "array", "items": {"$ref": "#/$defs/item_id"}},
            "back_floor": {"description": "Items that open the back floor's entrance. Empty if left out.", "type": "array", "items": {"$ref": "#/$defs/item_id"}},
        },
        "required": ["dungeon"],
        "additionalProperties": False,
    }}},
    ["dungeons"],
))

# ---- dungeon_rules, qol_features (port/src/dungeon/rules.cpp, port/src/qol/features.cpp) ----

add(gameplay(
    "dungeon_rules", "Noktus dungeon rules",
    "gameplay/dungeon/rules.json: switches for the dungeon's own changes (dungeon::LoadRules). The highest-priority usable document wins whole; a switch left out is off.",
    {
        "key_item_filter": {"description": "A dungeon event's item window lists only the items it takes. Off if left out.", "type": "boolean", "default": False},
        "auto_open_locked_doors": {"description": "Cross at a locked room door opens it when the bag holds its key. Off if left out.", "type": "boolean", "default": False},
    }, [],
))
add(gameplay(
    "qol_features", "Noktus quality-of-life switches",
    "gameplay/qol/features.json: the Quality of Life pack's switches (qol::Load). The highest-priority usable document wins whole; a switch left out is off.",
    {
        "party_pool_restoration": {"description": "Healing water and heal zones refill every party member's HP and water. Off if left out.", "type": "boolean", "default": False},
        "inventory_auto_repair": {"description": "An Auto Repair Powder in the bag saves a breaking weapon. Off if left out.", "type": "boolean", "default": False},
        "steady_favourite_food": {"description": "A favourite food's defense is its least for a ranged fighter, its most for melee. Off if left out.", "type": "boolean", "default": False},
    }, [],
))

# ---- combat_actions (port/src/combat/actions.cpp) ----

FRAME = {"type": "number"}
KNOCKBACK = {"description": "How hard the hit throws what it hits back, from where the character stands; none if left out.", "type": "object",
             "properties": {"speed": {"type": "number", "minimum": 0, "maximum": 100}, "decay": {"type": "number", "minimum": 0, "maximum": 100}},
             "required": ["speed", "decay"], "additionalProperties": False}
SHOT_DAMAGE = {"description": "The shot's damage as a share of the weapon's (1 if left out).", "type": "number", "minimum": 0, "maximum": 100}
SHOT_POINT = {"description": "The held weapon's frame it leaves from (\"eff30\", \"dcol0\").", "type": "string", "minLength": 1}
# Each shot: its fields and those it needs.
SHOTS = {
    "pebble": ({"point": SHOT_POINT, "speed": {"description": "Its speed (retail's 5, or 3.5 aimed).", "type": "number", "minimum": 0, "maximum": 100},
                "damage": SHOT_DAMAGE}, ["point", "speed"]),
    "shockwave": ({"point": SHOT_POINT, "damage": SHOT_DAMAGE, "knockback": {**KNOCKBACK, "description": "Set on the last hit record, from where the character stands."}}, ["point"]),
    "spell": ({"damage": SHOT_DAMAGE, "twin": {"description": "Its echo fired after it, along its path.", "type": "boolean"}}, []),
}
COMBAT_KINDS = {
    "attack": ({
        "points": {"description": "Its spheres: the held weapon's frames they sit at, one sphere each, in turn (\"dcol1\").", "type": "array", "items": {"type": "string", "minLength": 1}},
        "capsules": {"description": "Its capsules, after its spheres: each two of the held weapon's frames, its ends ([\"dcol0\", \"dcol1\"], hilt to tip); a weapon with one of them hits with a sphere there.", "type": "array",
                     "items": {"type": "array", "minItems": 2, "maxItems": 2, "items": {"type": "string", "minLength": 1}}},
        "radius": {"description": "Its spheres' and capsules' radius.", "type": "number", "exclusiveMinimum": 0, "maximum": 1000},
        "damage": {"description": "What the attack's damage is multiplied by, from this event on in the tick (1 if left out).", "type": "number", "minimum": 0, "maximum": 100},
        "attack": {"description": "The hit's attack number: 0 a swing, 1 a charge's run, 2 a charge, 3 a special (0 if left out).", "type": "integer", "minimum": 0, "maximum": 9},
        "knockback": KNOCKBACK,
    }, ["radius"]),
    "sound": ({"sound": {"description": "The game's sound effect of that number.", "type": "integer", "minimum": 0, "maximum": 65535}}, ["sound"]),
    "trail": ({
        "hold": {"description": "Ticks the held weapon's trail is laid at full strength.", "type": "integer", "minimum": 0, "maximum": 3600},
        "fade": {"description": "How fast it fades while held (retail's 16 to 32).", "type": "number", "minimum": 1, "maximum": 1000},
        "fade_out": {"description": "How fast it fades once the hold is over.", "type": "number", "minimum": 1, "maximum": 1000},
    }, ["hold", "fade", "fade_out"]),
    "move": ({
        "power": {"description": "How hard the action pushes the character along, forward (retail's 0.17 to 0.25; 0 stops it).", "type": "number", "minimum": -100, "maximum": 100},
        "decay": {"description": "What a tick takes from the push.", "type": "number", "minimum": 0, "maximum": 100},
    }, ["power", "decay"]),
    "shake": ({
        "height": {"description": "The camera shake's height.", "type": "number", "minimum": 0, "maximum": 100},
        "decay": {"description": "What a tick takes from it.", "type": "number", "minimum": 0, "maximum": 100},
        "frames": {"description": "Its ticks.", "type": "integer", "minimum": 0, "maximum": 3600},
    }, ["height", "decay", "frames"]),
    "leap": ({
        "gravity": {"description": "The pull a tick (Toan's 0.1).", "type": "number", "minimum": 0.001, "maximum": 10},
        "frames": {"description": "Ticks until the character lands (Toan's 40).", "type": "number", "minimum": 1, "maximum": 3600},
    }, ["gravity", "frames"]),
    "wear": ({"amount": {"description": "Wear on the held weapon (its durability's loss, as a swing's).", "type": "number", "minimum": 0, "maximum": 100}}, ["amount"]),
    "shot": ({}, ["shot"]),
    "end_charge_glow": ({}, []),
}
WINDOW = {
    "from": {**FRAME, "description": "Its first frame, from the action's first (before it where negative), included."},
    "after": {**FRAME, "description": "The frame it starts just after, in place of from."},
    "to": {**FRAME, "description": "Its last frame, included."},
    "until": {**FRAME, "description": "The frame it ends short of, in place of to."},
    "in_action": {"description": "Plays only while the character's logic is in this action (its number), not just while its frames play; retail's trails, moves, leap and shots were so.", "type": "boolean"},
}
CHARGE = {"charge": {"description": "Plays on a spell charged its whole 60 ticks (full) or let go sooner (short) alone.", "enum": ["full", "short"]}}


def combat_event(ruby):
    """An event of a track: Ruby's may hold a charge, a spell and end_charge_glow, which are hers alone (combat::Event)."""
    kinds = {kind: value for kind, value in COMBAT_KINDS.items() if ruby or kind != "end_charge_glow"}
    shots = {shot: value for shot, value in SHOTS.items() if ruby or shot != "spell"}
    common = {**WINDOW, **(CHARGE if ruby else {})}
    branches = []
    for kind, (fields, needed) in kinds.items():
        allowed = {key: True for key in ["type", *common, *fields]}
        if kind == "shot":
            branches.append({"if": {"properties": {"type": {"const": "shot"}}, "required": ["type"]}, "then": {"required": ["shot"]}})
        if kind != "shot":
            branches.append({"if": {"properties": {"type": {"const": kind}}, "required": ["type"]},
                             "then": {"properties": {**allowed, **fields}, "required": needed, "additionalProperties": False,
                                      # An attack hits with spheres, capsules or both.
                                      **({"anyOf": [{"required": ["points"], "properties": {"points": {"minItems": 1}}},
                                                    {"required": ["capsules"], "properties": {"capsules": {"minItems": 1}}}]} if kind == "attack" else {})}})
            continue
        for shot, (shot_fields, shot_needed) in shots.items():
            branches.append({"if": {"properties": {"type": {"const": "shot"}, "shot": {"const": shot}}, "required": ["type", "shot"]},
                             "then": {"properties": {**allowed, "shot": True, **{key: True for key in shot_fields}, **shot_fields},
                                      "required": shot_needed, "additionalProperties": False}})
    return {
        "description": "One event of an action's track: its frames are the action's own, from its first in the character's key table (combat::Event).",
        "type": "object",
        "properties": {
            "type": {"description": "attack (spheres at the held weapon's points), sound, trail (the held weapon's), move (a push along), shake (the camera), leap (straight up), wear (on the held weapon), shot" + (", or end_charge_glow (puts out the glow her charge lit)." if ruby else "."), "enum": list(kinds)},
            "shot": {"description": "pebble (Xiao's: from point, forward, at the locked target or along the aimed view, at speed)" + (", spell (hers: from her own weapon frame; twin fires its echo after it)" if ruby else "") + " or shockwave (Goro's: from point, up, its knockback on the last hit record).", "enum": list(shots)},
            **common,
        },
        "required": ["type"],
        "allOf": [
            {"oneOf": [{"required": ["from"]}, {"required": ["after"]}]},
            {"oneOf": [{"required": ["to"]}, {"required": ["until"]}]},
            *branches,
        ],
    }


def combat_actions(ruby):
    return {"type": "array", "items": {
        "type": "object",
        "properties": {
            "action": {"description": "The action's number in the key table (its configuration's KEY lines, from 0).", "type": "integer", "minimum": 0, "maximum": 255},
            "name": {"description": "The action's name in the key table, for the reader.", "type": "string"},
            "events": {"type": "array", "items": {"$ref": "#/$defs/combat_event_ruby" if ruby else "#/$defs/combat_event"}},
        },
        "required": ["action", "events"],
        "additionalProperties": False,
    }}
add(gameplay(
    "combat_actions", "Noktus combat actions",
    "gameplay/combat/actions.json: each character's actions' event tracks: attacks, shots, sounds, trails, moves, leaps, shakes and wear (combat::LoadActions). The highest-priority usable document wins whole; with none in a pack or the data, the copy shipped beside the game.",
    {
        "characters": {
            "description": "Each character's actions, by name.",
            "type": "object",
            "propertyNames": {"enum": ["toan", "xiao", "goro", "ruby", "ungaga", "osmond"]},
            "properties": {
                name: {
                    "type": "object",
                    "properties": {
                        "actions": {**combat_actions(name == "ruby"), "description": "Its actions, numbered by its model's key table."},
                        **({"aimed_actions": {**combat_actions(name == "ruby"), "description": "The aimed view's, numbered by its hands' key table (hand_up)."}} if aims else {}),
                        "body": {"description": "Its body as a target (docs/COMBAT_ACTIONS.md, Bodies): an upright cylinder from its feet that monsters' spheres are tested against, its top their shots'; the height also places the aimed view's camera and hands, the marker over it and its damage numbers. Retail's heights and line if left out.",
                                 "type": "object",
                                 "properties": {"height": {"description": "How tall it stands (retail's 14 to 18).", "type": "number", "exclusiveMinimum": 0, "maximum": 100},
                                                "radius": {"description": "How far around its upright axis it's reached, for spheres and shots (0, retail's line, if left out).", "type": "number", "minimum": 0, "maximum": 100},
                                                "pivot": {"description": "Where its upper body tilts, while locked on, toward a target standing higher or lower (docs/COMBAT_ACTIONS.md, Pivot); none if left out.",
                                                          "type": "object",
                                                          "properties": {"point": {"description": "The joint, by its frame's name (\"jnt2_1\"): it and all under it tilt.", "type": "string", "minLength": 1},
                                                                         "most": {"description": "The most it tilts, in degrees (30 if left out).", "type": "number", "minimum": 0, "maximum": 60},
                                                                         "level": {"description": "How high over its feet a target needs no tilt (8, retail's lock-on point over a monster, if left out).", "type": "number", "minimum": -100, "maximum": 100}},
                                                          "required": ["point"], "additionalProperties": False}},
                                 "required": ["height"], "additionalProperties": False},
                    },
                    "additionalProperties": False,
                }
                for name, aims in (("toan", False), ("xiao", True), ("goro", False), ("ruby", True), ("ungaga", False), ("osmond", True))
            },
        },
    }, ["characters"], defs={"combat_event": combat_event(False), "combat_event_ruby": combat_event(True)},
))

# ---- combat_monsters (port/src/combat/monsters.cpp) ----

MONSTER_FRAME = {"type": "number", "minimum": -100000, "maximum": 100000}
MONSTER_POINT = {"description": "The model's frame the sphere follows (\"dcol0\", \"bcol0\", \"mcol0\"); a frame it hasn't makes no sphere.", "type": "string", "minLength": 1}
MONSTER_RADIUS = {"description": "The sphere's (or capsule's) radius.", "type": "number", "exclusiveMinimum": 0, "maximum": 1000}
MONSTER_CAPSULE = {"description": "In place of point, a capsule: the model's two frames that are its ends ([\"bcol0\", \"bcol1\"]); a model with one of them makes a sphere there.",
                   "type": "array", "minItems": 2, "maxItems": 2, "items": {"type": "string", "minLength": 1}}
# A shape: a sphere at point or a capsule, one of them.
MONSTER_SHAPE = {"oneOf": [{"required": ["point"]}, {"required": ["capsule"]}]}
MONSTER_ACTION = {"description": "The action its frames count from: its number in the model's key table (its info.cfg's KEY lines, from 0).", "type": "integer", "minimum": 0, "maximum": 255}
MONSTER_NAME = {"description": "The action's name in the key table, for the reader.", "type": "string"}
MONSTER_DEFS = {
    "species_id": {"description": "A monster table entry's ID (enemies/species.cpp), such as vanilla:cave_bat.", "type": "string", "enum": V["monsters"]},
    "monster_spheres": {
        "description": "A species' spheres; each list given replaces what its script sets for it (its AI's too), one left out keeps the script's.",
        "type": "object",
        "properties": {
            "attacks": {"description": "Spheres (or capsules) it hits with, at most 16.", "type": "array", "maxItems": 16, "items": {
                "type": "object",
                "properties": {
                    "action": MONSTER_ACTION, "name": MONSTER_NAME,
                    "after": {**MONSTER_FRAME, "description": "It's live just after this frame of the action..."},
                    "until": {**MONSTER_FRAME, "description": "...and short of this one."},
                    "point": MONSTER_POINT, "capsule": MONSTER_CAPSULE, "radius": MONSTER_RADIUS,
                    "damage": {"description": "Its damage (twice as much while the monster is angry).", "type": "integer", "minimum": 0, "maximum": 1000000},
                    "flags": {"description": "What its hit does besides damage, the game's bits (0 if left out).", "type": "integer", "minimum": 0, "maximum": 2147483647},
                    "kind": {"description": "The game's kind of hit (0 if left out); 3 throws the player.", "type": "integer", "minimum": 0, "maximum": 255},
                    "angle": {"description": "Kind 3's throw, in degrees from the monster's facing; 0 (if left out) away from it.", "type": "number", "minimum": -360, "maximum": 360},
                },
                "required": ["action", "after", "until", "radius", "damage"],
                **MONSTER_SHAPE,
                "additionalProperties": False,
            }},
            "body": {"description": "Spheres (or capsules) it's hit on, at most 16.", "type": "array", "maxItems": 16, "items": {
                "type": "object",
                "properties": {
                    "point": MONSTER_POINT, "capsule": MONSTER_CAPSULE, "radius": MONSTER_RADIUS, "action": MONSTER_ACTION, "name": MONSTER_NAME,
                    "after": {**MONSTER_FRAME, "description": "With action: it's hit on just after this frame of the action..."},
                    "to": {**MONSTER_FRAME, "description": "...to this one, included. Without them it's always hit on."},
                    "damage_taken": {"description": "Percent of each character's damage it takes (100 if left out).", "type": "object",
                                     "propertyNames": {"enum": ["toan", "xiao", "goro", "ruby", "ungaga", "osmond"]},
                                     "additionalProperties": {"type": "integer", "minimum": 0, "maximum": 100000}},
                },
                "required": ["radius"],
                **MONSTER_SHAPE,
                "dependentRequired": {"action": ["after", "to"], "after": ["action", "to"], "to": ["action", "after"]},
                "additionalProperties": False,
            }},
            "guard": {"description": "Frames it blocks on, at most 3.", "type": "array", "maxItems": 3, "items": {
                "type": "object",
                "properties": {
                    "action": MONSTER_ACTION, "name": MONSTER_NAME,
                    "from": {"description": "Its first frame of the action, included (whole frames).", "type": "integer", "minimum": -100000, "maximum": 100000},
                    "to": {"description": "Its last, included.", "type": "integer", "minimum": -100000, "maximum": 100000},
                },
                "required": ["action", "from", "to"],
                "additionalProperties": False,
            }},
            "move": {"description": "Spheres that keep the player out, at most 12 (spheres only).", "type": "array", "maxItems": 12, "items": {
                "type": "object", "properties": {"point": MONSTER_POINT, "radius": MONSTER_RADIUS}, "required": ["point", "radius"], "additionalProperties": False,
            }},
        },
        "additionalProperties": False,
    },
}
add(gameplay(
    "combat_monsters", "Noktus monsters' combat spheres",
    "gameplay/combat/monsters.json: the spheres species hit with, are hit on, block with and keep the player out with, in place of their scripts' (combat::monsters::LoadMonsters). Every pack's is read, the lowest priority's first, a species named again replacing it. darkcloud --export-monster-combat FILE writes the game's own from the disc's scripts.",
    {"monsters": {"description": "Species by their IDs.", "type": "object", "propertyNames": {"$ref": "#/$defs/species_id"},
                  "additionalProperties": {"$ref": "#/$defs/monster_spheres"}}},
    ["monsters"], defs=MONSTER_DEFS,
))

# ---- dungeon_loot (port/src/dungeon/loot.cpp) ----

ITEM_LIST = {"type": "array", "items": {"$ref": "#/$defs/item_id"}}
LOOT_DEFS = {
    "chests": {
        "description": "The lists a treasure box draws from, at most 4 (Reader::Chests). A floor's own list wins over its half's.",
        "type": "array",
        "maxItems": 4,
        "items": {
            "type": "object",
            "properties": {
                "floor": {"description": "\"lower\" (before floorNum's midpoint), \"upper\" (from it on), or a floor counted from 1, below 255.", "anyOf": [{"enum": ["lower", "upper"]}, {"type": "integer", "minimum": 1, "maximum": 254}]},
                "items": {**ITEM_LIST, "description": "Item IDs, at most 128. An ID no loaded item has is reported and left out.", "maxItems": 128},
            },
            "required": ["floor", "items"],
            "additionalProperties": False,
        },
    },
    "offers": {
        "description": "The clown's two offers, each a list of 1 to 64 item IDs (Reader::Clown); IDs no item has are dropped before the count.",
        "type": "array",
        "minItems": 2,
        "maxItems": 2,
        "items": {**ITEM_LIST, "minItems": 1, "maxItems": 64},
    },
    "clown": {
        "description": "The clown's offers for each half of the dungeon.",
        "type": "object",
        "properties": {"lower": {"$ref": "#/$defs/offers"}, "upper": {"$ref": "#/$defs/offers"}},
        "required": ["lower", "upper"],
        "additionalProperties": False,
    },
    "patch_chests": {
        "description": "A patch's box lists: a list of them replaces them all (as a full document's); an object keyed \"lower\", \"upper\" or a floor's number changes only the lists it names, each replaced or added to and taken from. A floor without its own list draws from its half's, so one added to or taken from starts as a copy of its half's (the halves changed first); at most 4 lists, 128 items each (Reader::PatchChests).",
        "anyOf": [
            {"$ref": "#/$defs/chests"},
            {"type": "object", "propertyNames": {"description": "\"lower\", \"upper\" or a floor from 1 to 254 (Reader::ChestFloor).", "pattern": "^(lower|upper|[1-9][0-9]?|1[0-9]{2}|2[0-4][0-9]|25[0-4])$"},
             "additionalProperties": list_edit({"$ref": "#/$defs/item_id"}, "The floor's list, at most 128 items.", 128)},
        ],
    },
    "patch_clown": {
        "description": "A patch's clown offers: only the halves it names, each its two offers, each replaced or added to and taken from, ending with 1 to 64 items (Reader::PatchClown).",
        "type": "object",
        "properties": {half: {"type": "array", "minItems": 2, "maxItems": 2, "items": list_edit({"$ref": "#/$defs/item_id"}, "An offer's list.", 64, 1)} for half in ("lower", "upper")},
        "additionalProperties": False,
    },
    "turned_down": {
        "description": "Each item's chance out of 100 of being drawn and put back; an item left out is never turned down (Reader::TurnedDown). A full document replaces the dungeon's; a patch adds to and changes them.",
        "type": "object",
        "propertyNames": {"$ref": "#/$defs/item_id"},
        "additionalProperties": {"type": "integer", "minimum": 0, "maximum": 100},
    },
}
for patch in (False, True):
    chests = "#/$defs/patch_chests" if patch else "#/$defs/chests"
    clown = "#/$defs/patch_clown" if patch else "#/$defs/clown"
    fields = {
        "dungeon": {"$ref": "#/$defs/dungeon"},
        "turned_down": {"$ref": "#/$defs/turned_down"},
        "chests": {"$ref": chests},
        "back_floor_chests": {"$ref": chests},
        "clown": {"$ref": clown},
        "back_floor_clown": {"$ref": clown},
    }
    row = {"type": "object", "properties": fields, "required": ["dungeon"] if patch else list(fields), "additionalProperties": False}
    name = "dungeon_loot_patch" if patch else "dungeon_loot"
    if patch:
        description = "gameplay/dungeon/loot.patch.json: changes some dungeons' loot. Each pack's patch applies over loot.json, the lowest priority's first; a row names a dungeon and the fields it changes (dungeon::LoadLoot). One that cannot be used is left out whole; replacing what another pack changed is said, a conflict in the mod report."
        dungeons = {"type": "array", "items": row}
    else:
        description = "gameplay/dungeon/loot.json: what treasure boxes and the clown give in each dungeon (dungeon::LoadLoot). Every dungeon, vanilla:divine_beast_cave to vanilla:demon_shaft, once, with every field."
        dungeons = {"type": "array", "items": row, "minItems": 7, "maxItems": 7}
    add(gameplay(name, f"Noktus {name}", description, {"dungeons": dungeons}, ["dungeons"], LOOT_DEFS))

# ---- enemies (port/src/enemies/floors.cpp, docs/ENEMIES.md) ----

ENEMY_DEFS = {
    "species_id": {"description": "A monster table entry's ID (enemies/species.cpp), such as vanilla:cave_bat. The game reports an ID no species has and leaves it out of its list.", "type": "string", "enum": V["monsters"]},
    "floor_species": {"description": "The species a floor lays out, at most nine (the kinds a floor loads). A story floor's script places monsters by their place in the list, so keep its length and order there.", "type": "array", "maxItems": 9, "items": {"$ref": "#/$defs/species_id"}},
}
ENEMY_DUNGEON = {"$ref": "#/$defs/dungeon"}
_side = {"description": "Every floor of the dungeon, in order, each its list (Reader::Side): " + ", ".join(map(str, V["enemy_floors"])) + " floors by dungeon.", "type": "array", "items": {"$ref": "#/$defs/floor_species"}}
_row = {"type": "object", "properties": {"dungeon": ENEMY_DUNGEON, "floors": _side, "back_floors": _side}, "required": ["dungeon", "floors", "back_floors"], "additionalProperties": False}
add(gameplay("enemy_floors", "Noktus enemy_floors", "gameplay/enemies/floors.json: each dungeon's floor lists, front and back (enemies::LoadFloors). Every dungeon, vanilla:divine_beast_cave to vanilla:demon_shaft, once. docs/ENEMIES.md.",
             {"dungeons": {"type": "array", "items": _row, "minItems": 7, "maxItems": 7}}, ["dungeons"], ENEMY_DEFS))
_patch_side = {"description": "Floor numbers from 1 to the dungeon's count, each to its list, replaced, or added to and taken from (a species already there isn't added again); at most nine after (Reader::PatchSide).", "type": "object", "propertyNames": {"pattern": "^[1-9][0-9]*$"},
               "additionalProperties": list_edit({"$ref": "#/$defs/species_id"}, "The floor's species.", 9)}
_patch_row = {"type": "object", "properties": {"dungeon": ENEMY_DUNGEON, "floors": _patch_side, "back_floors": _patch_side}, "required": ["dungeon"], "additionalProperties": False}
add(gameplay("enemy_floors_patch", "Noktus enemy_floors_patch", "gameplay/enemies/floors.patch.json: changes some floors' monsters. Each pack's patch applies over floors.json, the lowest priority's first, whole or not at all (enemies::LoadFloors); replacing a floor's list another pack changed is said, a conflict in the mod report. docs/ENEMIES.md.",
             {"dungeons": {"type": "array", "items": _patch_row}}, ["dungeons"], ENEMY_DEFS))

# ---- fishing (port/src/fishing/host.cpp, stages.cpp) ----

FISH_DEFS = {
    "model_path": {
        "description": "The fish's model, a path in the data: lower-case letters, digits, _, / and ., not starting with / and without .. (fishing ValidModel).",
        "type": "string",
        "pattern": "^(?!/)(?!.*\\.\\.)[a-z0-9_/.]+$",
    },
    "affinity": {
        "description": "Baits the species likes, by item ID. A bait left out is liked at its default_affinity (0 for retail's). Each bait once; it must be an item with the Bait trait (fishing::ParseFish).",
        "type": "array",
        "items": {
            "type": "object",
            "properties": {
                "bait": {"$ref": "#/$defs/item_id"},
                "affinity": {"description": "0 to 2: a fish notices it at liking x 0.3 and takes it at x 0.5, so 2 is the most that means anything.", "type": "number", "minimum": 0, "maximum": 2},
            },
            "required": ["bait", "affinity"],
            "additionalProperties": False,
        },
    },
    "fight_settings": {
        "description": "What fight stages read about the species, or null (fishing::ParseFish).",
        "anyOf": [
            {"type": "object", "properties": {"pull": {"description": "Its pull in the tension fight, above 0 and at most 10. 1 if left out.", "type": "number", "exclusiveMinimum": 0, "maximum": 10, "default": 1}}, "additionalProperties": False},
            {"type": "null"},
        ],
    },
}
FISH_COMMON = {
    "model": {"$ref": "#/$defs/model_path"},
    "model_size": {"description": "Model scale, above 0.", "type": "number", "exclusiveMinimum": 0},
    "min_size": {"description": "The kind's usual size, above 0, the centre of the size roll.", "type": "number", "exclusiveMinimum": 0},
    "max_size": {"description": "Largest size, above min_size.", "type": "number", "exclusiveMinimum": 0},
    "min_fp": {"description": "Fish points at min_size, 0 or more.", "type": "integer", "minimum": 0, "maximum": 2147483647},
    "max_fp": {"description": "Fish points at max_size, 0 or more.", "type": "integer", "minimum": 0, "maximum": 2147483647},
    "food_affinity": {"$ref": "#/$defs/affinity"},
    "item": {"description": "The item a kept catch becomes (the keep outcome), an item's ID, or null.", "anyOf": [{"$ref": "#/$defs/item_id"}, {"type": "null"}]},
    "fight": {"$ref": "#/$defs/fight_settings"},
}
fish_row = {
    "type": "object",
    "properties": {
        "fish_kind": {"description": f"Retail's kind, 0 to {V['fish_kinds'] - 1}; each once.", "type": "integer", "minimum": 0, "maximum": V["fish_kinds"] - 1},
        "id": {"description": "Must be vanilla:fish_<fish_kind> (fishing::ParseSpecies).", "enum": V["species"]},
        "name_msg": {"description": "Message number of its name, 0 to 32767.", "type": "integer", "minimum": 0, "maximum": 32767},
        "mardan_garayan": {"description": "Counts a catch toward the Mardan Garayan (retail: kinds 5 and 17).", "type": "boolean"},
        **FISH_COMMON,
    },
    "required": ["fish_kind", "id", "name_msg", "model", "model_size", "min_size", "max_size", "min_fp", "max_fp", "food_affinity", "mardan_garayan"],
    "additionalProperties": False,
}
add(gameplay(
    "fish", "Noktus fish species",
    "gameplay/fishing/fish.json: retail's 18 fish kinds (fishing::ParseSpecies). Every kind once; the first usable document wins whole. Fields the reader does not know are reported.",
    {"fish": {"type": "array", "items": fish_row, "minItems": V["fish_kinds"], "maxItems": V["fish_kinds"]}}, ["fish"], FISH_DEFS,
))
add(gameplay(
    "fish_species", "Noktus custom fish species",
    "gameplay/fishing/species/<namespace>.<name>.json: a species of a pack's own (fishing::ParseCustomSpecies). Custom species get kinds from 256 in ID order.",
    {
        "id": {"$ref": "#/$defs/custom_id", "description": "The species' ID; the file must be named for it, ':' as '.'."},
        "mardan_garayan": {"description": "Counts toward the Mardan Garayan. False if left out.", "type": "boolean", "default": False},
        "text": {
            "description": "The name by language file, at least one; falls back to en_gb, en_us, then the first given (fishing::SpeciesName).",
            "type": "object",
            "propertyNames": {"$ref": "#/$defs/language"},
            "minProperties": 1,
            "additionalProperties": {"type": "object", "properties": {"name": {"type": "string", "minLength": 1}}, "required": ["name"], "additionalProperties": False},
        },
        **FISH_COMMON,
    },
    ["id", "model", "model_size", "min_size", "max_size", "min_fp", "max_fp", "food_affinity", "text"], FISH_DEFS,
))

WEIGHTS = {
    "description": "Fish drawn by weight, at least one (fishing/stages.cpp ParseWeights).",
    "type": "array",
    "minItems": 1,
    "items": {
        "type": "object",
        "properties": {"fish": {"$ref": "#/$defs/species_id"}, "weight": {"description": "Above 0.", "type": "number", "exclusiveMinimum": 0}},
        "required": ["fish", "weight"],
        "additionalProperties": False,
    },
}


def stage_chain(kind, stages, other):
    """A stage object: its settings by its "stage" name, as fishing/framework.cpp Make picks the factory."""
    chain = {"errorMessage": f"No {kind} stage is called that (stages: {', '.join(stages)}).", "properties": {"stage": {"enum": list(stages)}}}
    for name in reversed(list(stages)):
        chain = {"if": {"properties": {"stage": {"const": name}}, "required": ["stage"]}, "then": stages[name], "else": chain}
    return {"description": other, "type": "object", "required": ["stage"], "properties": {"stage": {"description": "The stage's name.", "enum": list(stages)}}, "allOf": [chain]}


def settings(properties, required, description):
    return {"description": description, "type": "object", "properties": {"stage": {"type": "string"}, **properties}, "required": ["stage", *required], "additionalProperties": False}


STAGE_DEFS = {
    "weights": WEIGHTS,
    "spawn": stage_chain("spawn", {
        "retail": settings({
            "fish": {"$ref": "#/$defs/weights"},
            "rare": {
                "description": "The rare table, drawn from one time in the time of day's interval (RetailSpawn).",
                "type": "object",
                "properties": {
                    "interval": {"type": "object", "properties": {t: {"type": "integer", "minimum": 1, "maximum": 1000000} for t in ("day", "evening", "night", "morning")}, "required": ["day", "evening", "night", "morning"], "additionalProperties": False},
                    "fish": {"$ref": "#/$defs/weights"},
                },
                "required": ["interval", "fish"],
                "additionalProperties": False,
            },
        }, ["fish"], "Retail's spawn: each fish by weight from fish, or from rare one time in the interval (RetailSpawn)."),
    }, "The stage that chooses the place's fish."),
    "bite": stage_chain("bite", {
        "retail": settings({
            "hook_ticks": {"$ref": "#/$defs/span", "description": "How long a fish holds the hook: the fewest and the most ticks."},
            "lose_bait_early": {"$ref": "#/$defs/chance", "description": "Chance Cross on a nibble loses the bait."},
            "lose_bait_escaped": {"$ref": "#/$defs/chance", "description": "Chance a fish that lets go takes the bait."},
        }, ["hook_ticks", "lose_bait_early", "lose_bait_escaped"], "Retail's bite (RetailBite)."),
        "brisk": settings({
            "wait": {"$ref": "#/$defs/span", "description": "Ticks the chosen fish takes to come."},
            "retry": {"$ref": "#/$defs/ticks", "description": "Ticks before another roll when nothing came."},
            "nothing": {"description": "Weight of nothing coming, 0 or more.", "type": "number", "minimum": 0},
            "nibble": {"type": "object", "properties": {k: {"$ref": "#/$defs/span"} for k in ("low", "normal", "high")}, "required": ["low", "normal", "high"], "additionalProperties": False, "description": "Nibble ticks by the fish's liking."},
            "window": {"$ref": "#/$defs/span", "description": "Ticks the fish holds the hook."},
            "lose_bait_early": {"$ref": "#/$defs/chance"},
            "lose_bait_escaped": {"$ref": "#/$defs/chance", "description": "0 if left out.", "default": 0},
        }, ["wait", "retry", "nothing", "nibble", "window", "lose_bait_early"], "Dark Cloud 2's bite (BriskBite)."),
    }, "The stage that decides when a fish bites."),
    "fight": stage_chain("fight", {
        "retail": settings({"ticks": {"$ref": "#/$defs/ticks", "description": "Ticks of rumble before the fish is landed."}}, ["ticks"], "Retail's fight (RetailFight)."),
        "tension": settings({
            "land_distance": {"description": "0.5 to 1000.", "type": "number", "minimum": 0.5, "maximum": 1000},
            "min_ticks": {"$ref": "#/$defs/ticks"},
            "reel_speed": {"description": "0.001 to 100.", "type": "number", "minimum": 0.001, "maximum": 100},
            "lose_bait_snapped": {"$ref": "#/$defs/chance"},
            "veer_ticks": {"$ref": "#/$defs/ticks", "description": "60 if left out.", "default": 60},
            "ease": {"description": "How much tension falls a tick, 0 to 1; 0.005 if left out.", "type": "number", "minimum": 0, "maximum": 1, "default": 0.005},
        }, ["land_distance", "min_ticks", "reel_speed", "lose_bait_snapped"], "Dark Cloud 2's tension fight (TensionFight)."),
    }, "The stage that fights the hooked fish."),
    "outcome": stage_chain("outcome", {
        "retail": settings({}, [], "Retail's evaluation: Mardan Garayan count, points, records, message."),
        "keep": settings({
            "points": {"description": "Give the catch's points. False if left out.", "type": "boolean", "default": False},
            "records": {"description": "Keep records and the Mardan Garayan count. False if left out.", "type": "boolean", "default": False},
        }, [], "The fish into the bag as its species' item (KeepOutcome)."),
    }, "The stage that settles the catch."),
}
place_row = {
    "type": "object",
    "properties": {
        "spot": {"description": "0 Norune, 1 and 2 Matataki, 3 Queens, 4 Muska Lacka; each once.", "type": "integer", "minimum": 0, "maximum": 4},
        "id": {"description": "Must be the spot's: " + ", ".join(f"{i} {p}" for i, p in enumerate(PLACES)) + " (fishing::ParsePlaces).", "enum": PLACES},
        "fish_count": {"description": "Fish in the water, 1 to 6.", "type": "integer", "minimum": 1, "maximum": 6},
        "draw_under_water": {"description": "False only at the sea, whose fish aren't drawn.", "type": "boolean"},
        "spawn": {"$ref": "#/$defs/spawn"},
        "bite": {"$ref": "#/$defs/bite"},
        "fight": {"$ref": "#/$defs/fight"},
        "outcome": {"$ref": "#/$defs/outcome"},
    },
    "required": ["spot", "id", "fish_count", "draw_under_water", "spawn", "bite", "fight", "outcome"],
    "additionalProperties": False,
    "allOf": [{"if": {"properties": {"spot": {"const": i}}, "required": ["spot"]}, "then": {"properties": {"id": {"const": p}}}} for i, p in enumerate(PLACES)],
}
add(gameplay(
    "fishing_places", "Noktus fishing places",
    "gameplay/fishing/places.json: the five spots the town scripts open, each with its stages (fishing::ParsePlaces). Every spot once.",
    {"places": {"type": "array", "items": place_row, "minItems": 5, "maxItems": 5}}, ["places"], STAGE_DEFS,
))
add(gameplay(
    "fish_prizes", "Noktus fishing exchange prizes",
    f"gameplay/fishing/prizes.json: the exchange's {V['prizes']} prizes in order (fishing::ParsePrizes). The screen draws a fixed list, so there must be exactly {V['prizes']}.",
    {"prizes": {"type": "array", "minItems": V["prizes"], "maxItems": V["prizes"], "items": {
        "type": "object",
        "properties": {"item": {"$ref": "#/$defs/item_id", "description": "Any item, by ID; one no item has refuses the document."}, "price": {"description": "Fish points, 0 to 32767.", "type": "integer", "minimum": 0, "maximum": 32767}},
        "required": ["item", "price"],
        "additionalProperties": False,
    }}}, ["prizes"],
))

# ---- quest (port/src/quest/documents.cpp) ----

TEXT_KEY = {"description": "The name of one of the quest's texts (Parser::TextAt).", "type": "string"}
STAGE_NAME = {"description": "One of the quest's stages (Parser::Stage).", "type": "string"}
COLOR = {"description": "The choice's colour; white if left out (Parser::Color).", "enum": ["white", "yellow", "cyan", "green", "gold", "grey", "highlight"], "default": "white"}


def obj(properties, required, description=""):
    schema = {"type": "object", "properties": properties, "required": required, "additionalProperties": False}
    if description:
        schema["description"] = description
    return schema


CONDITIONS = {
    "at_stage": {"$ref": "#/$defs/stage_name", "description": "The quest is at this stage."},
    "at_stages": {"description": "The quest is at one of these stages.", "type": "array", "items": {"$ref": "#/$defs/stage_name"}},
    "has_item": {"description": "The player carries the item (count, 1 if left out).", "anyOf": [{"$ref": "#/$defs/item_id"}, obj({"item": {"$ref": "#/$defs/item_id"}, "count": INT32}, ["item"])]},
    "has_item_with": {"description": "Items with the trait between them (count, 1 if left out).", "anyOf": [{"$ref": "#/$defs/trait"}, obj({"trait": {"$ref": "#/$defs/trait"}, "count": INT32}, ["trait"])]},
    "has_money": {**INT32, "description": "The player has this much money."},
    "floor_reached": {**obj({"dungeon": {"$ref": "#/$defs/dungeon"}, "floor": {**INT32, "description": "0 if left out."}}, ["dungeon"]), "description": "The floor has been reached."},
    "dungeon_started": {"$ref": "#/$defs/dungeon", "description": "The dungeon has been entered."},
    "game_flag": {**INT32, "description": "The game flag is set."},
    "game_number_at_least": obj({"slot": INT32, "value": INT32}, ["slot", "value"]),
    "map_flag": obj({"map": INT32, "flag": INT32}, ["map", "flag"]),
    "part_placed": obj({"town": {"$ref": "#/$defs/town"}, "part": INT32}, ["town", "part"]),
    "part_complete": obj({"town": {"$ref": "#/$defs/town"}, "part": INT32}, ["town", "part"]),
    "event_done": obj({"town": {"$ref": "#/$defs/town"}, "part": INT32}, ["town", "part"]),
    "request_met": obj({"town": {"$ref": "#/$defs/town"}, "request": INT32}, ["town", "request"]),
    "villager_home": obj({"town": {"$ref": "#/$defs/town"}, "villager": INT32}, ["town", "villager"]),
    "party_member": {"description": "The character is in the party: a name or 0 to 5.", "anyOf": [{"enum": CHARACTERS}, {"type": "integer", "minimum": 0, "maximum": 5}]},
    "var_at_least": obj({"var": {"type": "string"}, "value": INT32}, ["var", "value"]),
    "caught_a_fish": {"description": "The player has caught a fish in this save. Must be true.", "const": True},
    "all": {"description": "Every condition holds.", "type": "array", "items": {"$ref": "#/$defs/condition"}},
    "any": {"description": "One condition holds.", "type": "array", "items": {"$ref": "#/$defs/condition"}},
    "not": {"$ref": "#/$defs/condition", "description": "The condition does not hold."},
}


def chain(cases, last):
    """if/then/else in the reader's order: the first case whose key is present decides the shape."""
    schema = last
    for keys, then in reversed(cases):
        test = {"required": [keys[0]]} if len(keys) == 1 else {"anyOf": [{"required": [k]} for k in keys]}
        schema = {"if": test, "then": then, "else": schema}
    return schema


BRANCHES = {"then": {"$ref": "#/$defs/steps", "description": "Run when it does what it says."}, "else": {"$ref": "#/$defs/steps", "description": "Run when it does not."}}
ARGS = {"description": "What fills the text's %1, %2... (Parser::ParseArgs).", "type": "array", "items": {"$ref": "#/$defs/arg"}}
STEP_OBJECT = chain([
    (["say_then_close"], obj({"say_then_close": {"$ref": "#/$defs/text_key"}, "args": ARGS}, ["say_then_close"], "A page that ends the conversation once read.")),
    (["say"], obj({"say": {"$ref": "#/$defs/text_key"}, "args": ARGS}, ["say"], "A page of text.")),
    (["ask"], obj({"ask": {"$ref": "#/$defs/text_key"}, "args": ARGS, "choices": {"type": "array", "items": {"$ref": "#/$defs/choice"}}}, ["ask", "choices"], "A question.")),
    (["show_scene"], obj({"show_scene": {"description": "A ui_scene's ID (gameplay/ui/scenes/), shown in the conversation's place until it closes (Scene::ShowScene). docs/UI_FRAMEWORK.md, \"Scenes from packs\".", "type": "string"}, "then": {"$ref": "#/$defs/steps", "description": "Run once the scene closes, as a choice of the quest runs."}}, ["show_scene"], "Shows a UI scene.")),
    (["stage"], obj({"stage": {"$ref": "#/$defs/stage_name"}}, ["stage"], "Moves the quest on.")),
    (["add_var"], obj({"add_var": {"type": "string"}, "value": INT32}, ["add_var", "value"], "Adds to a quest number.")),
    (["set_var"], obj({"set_var": {"type": "string"}, "value": INT32}, ["set_var", "value"], "Sets a quest number.")),
    (["give_item"], obj({"give_item": {"$ref": "#/$defs/item_id"}, **BRANCHES}, ["give_item"], "Gives the item; else where there is no room.")),
    (["take_item"], obj({"take_item": {"$ref": "#/$defs/item_id"}, **BRANCHES}, ["take_item"], "Takes the item; else where the player has none.")),
    (["show_item_received"], obj({"show_item_received": {"$ref": "#/$defs/item_id"}, **BRANCHES}, ["show_item_received"], "Shows the item received; else where the town cannot.")),
    (["give_money"], obj({"give_money": INT32}, ["give_money"], "Gives money.")),
    (["take_money"], obj({"take_money": INT32, **BRANCHES}, ["take_money"], "Takes money; else where the player has too little.")),
    (["if"], obj({"if": {"$ref": "#/$defs/condition"}, **BRANCHES}, ["if"], "Runs then or else by a condition.")),
    (["open_shop"], obj({"open_shop": {"$ref": "#/$defs/shop"}}, ["open_shop"], "Ends the conversation and opens a shop.")),
    (["say_talk_line"], obj({"say_talk_line": {"description": "Message number in the conversation's message file, 0 to 32767; villager k's lines start at 20 + 20k (Scene::SayTalkLine).", "type": "integer", "minimum": 0, "maximum": 32767}, "or": {"$ref": "#/$defs/text_key", "description": "The text for a town whose file has no such line; left out, no page."}}, ["say_talk_line"], "A page of the NPC's own talk line, as the game shows it.")),
    (["set_game_flag"], obj({"set_game_flag": {"description": "A game flag, 0 to 8191. The story reads them: keep a quest's own state in set_var.", "type": "integer", "minimum": 0, "maximum": 8191}}, ["set_game_flag"], "Sets a game flag, as the town scripts do.")),
    (["clear_game_flag"], obj({"clear_game_flag": {"description": "A game flag, 0 to 8191.", "type": "integer", "minimum": 0, "maximum": 8191}}, ["clear_game_flag"], "Clears a game flag.")),
    (["set_game_number"], obj({"set_game_number": {"$ref": "#/$defs/game_number"}}, ["set_game_number"], "Sets one of the game's 32 numbers.")),
    (["add_game_number"], obj({"add_game_number": {"$ref": "#/$defs/game_number"}}, ["add_game_number"], "Adds to one of the game's 32 numbers; it stops at the number's limits.")),
    (["set_map_flag"], obj({"set_map_flag": {"$ref": "#/$defs/map_flag"}}, ["set_map_flag"], "Sets a map's flag.")),
    (["clear_map_flag"], obj({"clear_map_flag": {"$ref": "#/$defs/map_flag"}}, ["clear_map_flag"], "Clears a map's flag.")),
], {"not": {}, "errorMessage": "No such step: a step is \"back\", \"close\" or an object whose first known key is say, say_then_close, ask, show_scene, stage, set_var, add_var, give_item, take_item, show_item_received, give_money, take_money, if, open_shop, say_talk_line, set_game_flag, clear_game_flag, set_game_number, add_game_number, set_map_flag or clear_map_flag."})
STEP_VERBS = ["say", "say_then_close", "ask", "show_scene", "stage", "set_var", "add_var", "give_item", "take_item", "show_item_received", "give_money", "take_money", "if", "open_shop", "say_talk_line", "set_game_flag", "clear_game_flag", "set_game_number", "add_game_number", "set_map_flag", "clear_map_flag"]
BY_SPECIES = {"not": {}, "errorMessage": "fish_species counts by species alone (Parser::ParseCounter)"}
NOT_SO = {"not": {}, "errorMessage": "cannot count fish_points so: it counts every catch's points (Parser::ParseCounter)"}
QUEST_DEFS = {
    "game_number": obj({"slot": {"description": "0 to 31.", "type": "integer", "minimum": 0, "maximum": 31}, "value": INT32}, ["slot", "value"], "One of the game's numbers (quest/documents.cpp, checked as the document is read)."),
    "map_flag": obj({"map": {"description": "0 to 79.", "type": "integer", "minimum": 0, "maximum": 79}, "flag": {"description": "1 to 511.", "type": "integer", "minimum": 1, "maximum": 511}}, ["map", "flag"], "A map's flag; the map in play's is live."),
    "stage_name": STAGE_NAME,
    "text_key": TEXT_KEY,
    "color": COLOR,
    "trait": {"description": "An item trait (Parser::ParseCondition).", "enum": ["fish", "bait", "rod", "key_item", "quest_item", "dungeon_key"]},
    "condition": {
        "description": "A condition: an object with one member, the condition's name (Parser::ParseCondition).",
        "type": "object",
        "minProperties": 1,
        "maxProperties": 1,
        "properties": CONDITIONS,
        "additionalProperties": False,
    },
    "arg": {
        "description": "One argument: var, var_left, system_text, item_name or item_count, checked in that order (Parser::ParseArgs).",
        "type": "object",
        "minProperties": 1,
        "allOf": [chain([
            (["var"], obj({"var": {"type": "string", "description": "A quest number."}}, ["var"])),
            (["var_left"], obj({"var_left": {"type": "string"}, "of": INT32}, ["var_left", "of"], "of less the number.")),
            (["system_text"], obj({"system_text": INT32, "or": {"type": "string", "description": "Said where the data has no such message."}}, ["system_text"], "A system message, such as a town's name.")),
            (["item_name"], obj({"item_name": {"$ref": "#/$defs/item_id"}}, ["item_name"])),
            (["item_count"], obj({"item_count": {"$ref": "#/$defs/item_id"}}, ["item_count"])),
        ], {"not": {}, "errorMessage": "No such argument: var, var_left, system_text, item_name or item_count."})],
        "properties": {k: {} for k in ("var", "var_left", "of", "system_text", "or", "item_name", "item_count")},
    },
    "step": {
        "description": "A step (Parser::ParseStep): \"back\", \"close\", or an object.",
        "anyOf": [
            {"enum": ["back", "close"]},
            {"type": "object", "minProperties": 1, "properties": {k: {} for k in STEP_VERBS + ["args", "choices", "value", "then", "else"]}, "allOf": [STEP_OBJECT]},
        ],
    },
    "steps": {"type": "array", "items": {"$ref": "#/$defs/step"}},
    "choice": obj({"label": {"$ref": "#/$defs/text_key"}, "color": {"$ref": "#/$defs/color"}, "steps": {"$ref": "#/$defs/steps"}}, ["label", "steps"], "One of a question's choices."),
    "shop": obj({
        "look_of_shop": {**INT32, "description": "The retail item shop the screen is laid out as."},
        "keeper": {"description": "speaker (the default) puts the villager spoken to behind the counter; retail keeps look_of_shop's.", "enum": ["speaker", "retail"], "default": "speaker"},
        "goods": {"type": "array", "items": obj({"item": {"$ref": "#/$defs/item_id"}, "price": {**INT32, "description": "Buying price; the shop clamps it to 0 to 32767 (custom_shop.cpp)."}}, ["item", "price"])},
        "lines": {"description": "The shopkeeper's lines, by moment, each a text (Parser::ParseShop).", "type": "object", "propertyNames": {"enum": ["greeting", "browsing", "selling", "not_enough_money", "no_room", "confirm", "thanks", "goodbye"]}, "additionalProperties": {"$ref": "#/$defs/text_key"}},
    }, ["look_of_shop", "goods"], "A custom shop (docs/QUEST_FRAMEWORK.md, \"Shops\")."),
    "counter": {
        "description": "What the quest counts from fishing's catches (Parser::ParseCounter).",
        "type": "object",
        "properties": {
            "count": {"enum": ["fish_caught", "fish_species", "largest_fish", "fish_points"]},
            "var": {"type": "string", "description": "The quest number it counts into."},
            "species": {"description": "A species' ID (fish_caught, largest_fish), or a list of them (fish_species)."},
            "place": {"type": "string", "description": "A place's ID, such as vanilla:queens."},
            "bait": {"type": "string", "description": "A bait's item ID."},
            "min_size": {**INT32, "description": "The smallest size that counts; 0 if left out."},
            "while_at": {"type": "array", "items": {"$ref": "#/$defs/stage_name"}, "description": "Counts only at these stages."},
        },
        "required": ["count", "var"],
        "additionalProperties": False,
        "allOf": [
            {"if": {"properties": {"count": {"const": "fish_species"}}}, "then": {"required": ["species"], "properties": {"species": {"type": "array", "items": {"$ref": "#/$defs/species_id"}}, "place": BY_SPECIES, "bait": BY_SPECIES, "min_size": BY_SPECIES}}},
            {"if": {"properties": {"count": {"enum": ["fish_caught", "largest_fish"]}}}, "then": {"properties": {"species": {"$ref": "#/$defs/species_id"}}}},
            {"if": {"properties": {"count": {"const": "largest_fish"}}}, "then": {"properties": {"while_at": {"maxItems": 0, "errorMessage": "cannot count largest_fish so: it keeps the largest of the whole game, not only while_at (Parser::ParseCounter)"}}}},
            {"if": {"properties": {"count": {"const": "fish_points"}}}, "then": {"properties": {"while_at": {"maxItems": 0}, "species": NOT_SO, "place": NOT_SO, "bait": NOT_SO, "min_size": {"const": 0}}}},
        ],
    },
    "npc": obj({
        "town": {"$ref": "#/$defs/town"},
        "villager": {**INT32, "description": "The villager, as the dialog framework numbers them."},
        "message_file": {"type": "string", "description": "The message file the villager talks from."},
    }, [], "Who the choice is with; each field left out matches any (Parser::ParseNpc)."),
}
add(gameplay(
    "quest", "Noktus quest",
    "gameplay/quests/<id>.json: one quest (quest::LoadDocuments, Parser). The file is named for the ID, ':' as '.'. Unknown top-level fields are reported and ignored; inside rules, choices and steps an unknown name refuses the document.",
    {
        "id": {"description": "Lower-case letters, digits, _ and : (Parser). A namespace (chronicle:...) keeps a pack's quest apart from others'; the shipped ones have none. The file is the ID with ':' as '.'.", "type": "string", "pattern": "^[a-z0-9_:]+$"},
        "stages": {"description": "The stages, at least one, each once; the first is where the quest starts.", "type": "array", "items": {"type": "string"}, "minItems": 1, "uniqueItems": True},
        "rules": {"type": "array", "items": obj({"from": {"$ref": "#/$defs/stage_name"}, "when": {"$ref": "#/$defs/condition"}, "to": {"$ref": "#/$defs/stage_name"}}, ["from", "when", "to"], "Moves the quest from one stage to another when the condition holds.")},
        "options": {"type": "array", "items": obj({
            "npc": {"$ref": "#/$defs/npc"},
            "when": {"$ref": "#/$defs/condition", "description": "Left out: always."},
            "label": {"$ref": "#/$defs/text_key"},
            "color": {"$ref": "#/$defs/color"},
            "steps": {"$ref": "#/$defs/steps"},
        }, ["npc", "label", "steps"], "A choice in an NPC's menu.")},
        "counters": {"type": "array", "items": {"$ref": "#/$defs/counter"}},
        "text": {"description": "Each text's name and its English. Its lang key is quest.<id>.<name>.", "type": "object", "propertyNames": {"minLength": 1}, "additionalProperties": {"type": "string"}},
    },
    ["id", "stages"], QUEST_DEFS,
))

# ---- georama (port/src/georama/tables.cpp) ----

GEO_INT = INT32
add(gameplay(
    "georama_parts", "Noktus Georama parts",
    "gameplay/georama/parts.json: each town's parts and element records (georama ParseParts). A town left out keeps its compiled tables; a part or element left out of a given town is empty.",
    {"towns": {"type": "array", "items": obj({
        "town": {"$ref": "#/$defs/georama_town", "description": "Each once."},
        "parts": {"type": "array", "items": obj({
            "part": {"description": "0 to 23; each once.", "type": "integer", "minimum": 0, "maximum": 23},
            "max": {"description": "Most copies the player can hold, 0 to 32767.", "type": "integer", "minimum": 0, "maximum": 32767},
            "stackable": {**GEO_INT, "description": "Above 0: each Atla gives five copies, up to max."},
            "picture": {**GEO_INT, "description": "Cell of the part-picture sheet."},
            "name_message": {**GEO_INT, "description": "Its name, counted from the georama's first part message."},
            "kind": {**GEO_INT, "description": "Retail's classification."},
            "elements": {"description": "The pieces added to it, at most 6.", "type": "array", "maxItems": 6, "items": obj({
                "id": GEO_INT,
                "requires": {"description": "Element slot that must be in place first, -1 to 5; -1 (none) if left out.", "type": "integer", "minimum": -1, "maximum": 5, "default": -1},
                "models": {"description": "Model names it shows, at most 4.", "type": "array", "maxItems": 4, "items": {"type": "string"}},
                "villager": {**GEO_INT, "description": "Villager it belongs to; -1 (none) if left out.", "default": -1},
            }, ["id"])},
        }, ["part", "max", "stackable", "picture", "name_message", "kind"])},
        "elements": {"type": "array", "items": obj({
            "element": {"description": "0 to 99.", "type": "integer", "minimum": 0, "maximum": 99},
            "picture": GEO_INT,
            "name_message": GEO_INT,
            "unk_08": {**GEO_INT, "description": "Retail's, use unknown; 0 if left out.", "default": 0},
        }, ["element", "picture", "name_message"])},
    }, ["town", "parts", "elements"])}},
    ["towns"],
))
atla_row = {
    "type": "object",
    "properties": {
        "part": {"description": "A part of the dungeon's town, 0 to 39.", "type": "integer", "minimum": 0, "maximum": 39},
        "element": {"description": "An element, 0 to 59.", "type": "integer", "minimum": 0, "maximum": 59},
        "floor": {"description": "A floor counted from one (up to the dungeon's floors), or first_half or second_half.", "anyOf": [{"enum": ["first_half", "second_half"]}, {"type": "integer", "minimum": 1, "maximum": max(ATLA_FLOORS)}]},
        "count": {"description": "How many floors a half's Atla lies on, 1 to 100; 1 if left out.", "type": "integer", "minimum": 1, "maximum": 100, "default": 1},
    },
    "required": ["floor"],
    "oneOf": [{"required": ["part"]}, {"required": ["element"]}],
    "additionalProperties": False,
}
dungeon_cases = [{
    "if": {"properties": {"dungeon": {"enum": [name, "vanilla:" + name, index]}}, "required": ["dungeon"]},
    "then": {"properties": {"atla": {"items": {"properties": {"floor": {"anyOf": [{"enum": ["first_half", "second_half"]}, {"type": "integer", "maximum": floors}]}}}}}},
} for index, (name, floors) in enumerate(zip(GEORAMA_DUNGEONS, ATLA_FLOORS))]
add(gameplay(
    "georama_atla", "Noktus Georama Atla",
    "gameplay/georama/atla.json: which Atla each dungeon hands out (georama ParseAtla). A dungeon left out keeps its compiled list.",
    {"dungeons": {"type": "array", "items": {
        "type": "object",
        "properties": {
            "dungeon": {"$ref": "#/$defs/atla_dungeon", "description": "Each once."},
            "atla": {"description": "At most 100, as the save holds.", "type": "array", "maxItems": 100, "items": atla_row},
        },
        "required": ["dungeon", "atla"],
        "additionalProperties": False,
        "allOf": dungeon_cases,
    }}},
    ["dungeons"],
))

# ---- wind (port/src/world/wind.cpp) ----

_gusts = {"description": "How gusty, 0 to 1, 1 if left out: for Enhanced cloth how deep the game's gusts go (1 from still to full, 0 steady at full); for the grass how strong Noktus's own gusts are (docs/WIND.md, \"Gusts\").", "type": "number", "minimum": 0, "maximum": 1, "default": 1}
add(gameplay(
    "wind", "Noktus wind",
    "gameplay/visuals/wind.json: each place's wind, for what moves only for show (Enhanced cloth; world::wind::Load). In a town the game's own wind (each map's, an event's) tuned; in a dungeon, where the game blows none, the wind given here. Under cover (the map over a place) it's lessened, to a tenth under a roof. A town left out blows as the game does; a dungeon left out has none. docs/WIND.md.",
    {
        "towns": {"type": "array", "items": obj({
            "town": {"$ref": "#/$defs/georama_town", "description": "Each once."},
            "strength": {"description": "Times the game's wind (the game's default speed is 0.4): 0 to 4, 1 if left out.", "type": "number", "minimum": 0, "maximum": 4, "default": 1},
            "gusts": _gusts,
        }, ["town"])},
        "dungeons": {"type": "array", "items": obj({
            "dungeon": {"$ref": "#/$defs/dungeon", "description": "Each once."},
            "speed": {"description": "The wind's speed, as a town map's (the game's default 0.4): 0 to 4; 0, none, if left out.", "type": "number", "minimum": 0, "maximum": 4, "default": 0},
            "direction": {"description": "The way it blows, x, y and z in the world, any length but none: the game's default for towns, [0.3, 0, 0.1], if left out.",
                          "type": "array", "items": {"type": "number"}, "minItems": 3, "maxItems": 3},
            "gusts": _gusts,
        }, ["dungeon"])},
    }, []))


# ---- ground grass (port/src/world/grass.cpp) ----

add(gameplay(
    "grass", "Noktus grass",
    "gameplay/visuals/grass.json: how tall ground grass grows in each town, dungeon and scene (a town's sub-map), in metres (world::grass::Load); it grows where the ground's colour is grass's. A town left out grows it 0.25 m tall, a dungeon or a scene left out none; 0 grows none. And the pictures that are paths' ground laid over the grass, drawn with depth and a soft edge. docs/GRASS.md.",
    {"towns": {"type": "array", "items": obj({
        "town": {"$ref": "#/$defs/georama_town", "description": "Each once."},
        "height": {"description": "Metres, 0 to 1.5; 0 none.", "type": "number", "minimum": 0, "maximum": 1.5},
    }, ["town", "height"])},
     "dungeons": {"description": "Dungeons that grow grass on their floors (a floor the game draws blended too), under a ceiling 6 m over the player's feet, so a canopy overhead isn't taken for ground. Each once.", "type": "array", "items": obj({
        "dungeon": {"$ref": "#/$defs/dungeon", "description": "Each once."},
        "height": {"description": "Metres, 0 to 1.5; 0 none.", "type": "number", "minimum": 0, "maximum": 1.5},
    }, ["dungeon", "height"])},
     "scenes": {"description": "A town's sub-maps (the tree house, the Treant's grove, the story's scenes) that grow grass, each by its folder under gedit (s01). Each once.", "type": "array", "items": obj({
        "scene": {"description": "Its folder's name: s and two digits.", "type": "string", "pattern": "^s[0-9]{2}$"},
        "height": {"description": "Metres, 0 to 1.5; 0 none.", "type": "number", "minimum": 0, "maximum": 1.5},
    }, ["scene", "height"])},
     "paths": {"description": "Pictures that are paths' ground (a dirt patch laid over the grass, its edge its alpha), by their first level's path without its extension, as packs name pictures (export-png). Each once.", "type": "array", "uniqueItems": True,
               "items": {"type": "string", "pattern": "^[^\\\\:]+$", "minLength": 1}}}, []))


# ---- generated vegetation (port/src/world/vegetation.cpp) ----

add(gameplay(
    "vegetation", "Noktus generated vegetation",
    "gameplay/visuals/vegetation.json: which of the game's cutout pictures are what plants, and the generated models drawn in their place (world::vegetation::Load, game::crowns). The game ships none; the High Detail Meshes pack holds one. docs/VEGETATION.md.",
    {"crowns": {"type": "array", "items": obj({
        "picture": {"description": "The picture the crown's cards show, by its first level's path without its extension, as packs name pictures (export-png).", "type": "string", "pattern": "^[^\\\\:]+$", "minLength": 1},
        "region": {"description": "The crown's region of the picture, u0, v0, u1, v1 from 0 to 1 (v down the picture), its first corner before its second: a card whose every corner lies within it (a few texels' slack) is the crown's. One picture may hold several crowns; their regions don't overlap.",
                   "type": "array", "minItems": 4, "maxItems": 4, "items": {"type": "number", "minimum": 0, "maximum": 1}},
        "model": {"description": "The generated crown, a glTF from the data's root (a pack's): its nearest level the node \"lod0\", fitted to each tree's cards (its box onto theirs, +y up); \"lod1\", where it has one, in Georama's view once the crown is narrower than an eighth of its distance; \"lod0_limbs\" and \"lod1_limbs\", its limbs where the tree's own trunk isn't found; \"lobe\" nodes (translation its middle, scale its size) for limbs grown from the trunk, in lod0_limbs' material; a \"hub\" node where a palm's crown sets on its trunk's top, and with it a \"spread\" node (scale a factor) for the crown fitted that many times as large as the cards' box; a \"round\" node, on one flat card (a billboard) fitted to the card's width across both ways. docs/VEGETATION.md.", "type": "string", "pattern": "^[^\\\\:]+\\.(gltf|glb)$"},
        "only_joining": {"description": "Its cards taken only where they join another rule's cards in one plant (a palm's curling fronds, where the same picture also makes a ground fern); a plant only of such cards is left as the game's. False if left out.", "type": "boolean", "default": False},
        "by_corners": {"description": "Its plants its cards joined by their corners (a palm's crown, its fronds one piece meeting at its hub), not those whose boxes overlap, so palms whose fronds reach into each other stay apart, each on its own trunk; an only_joining rule's card over such plants (a curling frond under a crown) joins the one whose middle is nearest. Not with only_joining, each_card, poles, trunk, rock, bark, overgrown or mat. False if left out.", "type": "boolean", "default": False},
        "each_card": {"description": "Each of its cards a plant of its own: the model (its own unit up y from 0 to 1 from its origin) laid along the card, from its low v's end to its high v's, its x across the card against the way u grows and its z (x cross y) out of the face the card's picture reads from, scaled alike to the card's length (a strand: a vine, a moss garland, an ivy patch; a chain of cards reads as one strand). A model with \"rail\" and \"post\" nodes (a fence the game draws flat) makes each card poles instead, as a poles rule lays its model: each rail along the card at its translation's x of the way across from the card's low u edge, each post across it at its y of the way along, as thick as its scale of the card's width; a \"sag\" node (a rope railing drawn as a card of a hanging rope) a rope hung from the card's high v end's corners down through its translation's x of the way to its low v end's middle, as thick. All of a piece's drawn as one mesh. False if left out.", "type": "boolean", "default": False},
        "poles": {"description": "Each of its parts (its triangles joined by their corners: a board, a post, a rail) a pole: the model (a log of radius 1 round its own y, from 0 to 1 up it, its first primitive's picture round it once) laid along the part's longest way, as thick as the part is across, its first primitive's picture running on along it as far as the pole is long for its girth (a fence's rails and posts). All of a piece's drawn as one mesh. Not with each_card. False if left out.", "type": "boolean", "default": False},
        "rock": {"description": "Each of its parts (its triangles joined by their corners: a rock of a pile) a finer rock standing in for it: each triangle cut into sixteen, its facets rounded towards a stone's curve and its surface made rugged by a noise of its place (a fourteenth of its size at most), its own shape, place and pile kept, in its model's first material on its own uvs (each of the game's triangles projected along the axis it faces most, a picture's side to 30 units). Not with each_card, poles or trunk. False if left out.", "type": "boolean", "default": False},
        "trunk": {"description": "Each of its parts (its triangles joined by their corners: a tree's trunk, a branch) a round tube standing in for it (a part that forks, its trunk's and each branch's tubes), as thick as the part is at each height along it and shaded as the game shaded the part, in its model's first material: its picture round it once and up it from the tube's foot as far as each place's position along the game's band of its picture (this region, the way of the picture its uvs follow up it), so the picture paints the trunk once from foot to crown. The part's triangles still count as its tree's trunk, so a crown rule's limbs grow from it. Not with each_card, poles or rock. False if left out.", "type": "boolean", "default": False},
        "bark": {"description": "Each of its parts (its triangles joined by their corners: a trunk or branch the map itself draws) kept in its shape and place, made finer: each triangle cut into sixteen and its facets rounded, in its model's first material on its own uvs, which run the ways the game's do, each laid at the bark's real size (its model's \"bark_tile\" node's scale, units a side of the picture), round the part a whole number of times where the game's picture closes round it; moss over it where moss says, in the material its model's \"moss\" node names (its translation's y), standing off the bark by its scale. Not with each_card, poles, trunk or rock. False if left out.", "type": "boolean", "default": False},
        "overgrown": {"description": "Each group of its cards (those whose boxes overlap, as a plant's, only with this rule's own) whose uvs span 0.9 of this region each way (a sign's board showing its lettering whole) kept as the game draws it and overgrown with moss from its top down: each of its triangles as far as 0.85 of its model's \"moss\" node's x (units) below the group's top, standing that node's scale off it, in the material its y names, the picture laid along the group and down it at that many units a side. Not with each_card, poles, trunk, rock or bark. False if left out.", "type": "boolean", "default": False},
        "mat": {"description": "Each of its parts (its triangles joined by their corners: a card of moss over an eave or down a wall's top) drawn as its model's moss instead of the game's picture: each of its triangles on both its faces, each standing off its own side by its model's \"moss\" node's scale, in the material its y names, the picture across it at the part's size and down it across the part's own v from whichever end lies higher, cut at 0.85 of it. Not with each_card, poles, trunk, rock, bark or overgrown. False if left out.", "type": "boolean", "default": False},
        "fringe": {"description": "Each of its parts (its triangles joined by their corners: a card of growth at a wall's or a pillar's foot) kept as the game draws it and grown from its dense edge (where the picture's v is highest): a model with a \"moss\" node its layer laid over the part from that edge, on both its faces, thick there and cut at 0.85 of the way across, as a mat rule lays its moss; else the model (a tuft about a unit tall, laid as an each_card model is) standing straight up along that edge triangle by triangle, as tall as 0.7 of the band on a part standing up and 0.35 on one lying flat, which also has a sparser row of smaller tufts 0.4 of the band out, spaced 0.6 of their size apart. Not with each_card, poles, trunk, rock, bark, overgrown or mat. False if left out.", "type": "boolean", "default": False},
        "moss": {"description": "A bark rule's: where the game's picture of its parts has moss, thickest where its uv that way (way) is thick, running out at edge on either side of it (a band from a trunk's foot up it: way v; a strip along one side of a branch: way u).",
                 "type": "object", "properties": {
                     "way": {"description": "The way of the game's picture the moss runs out along: u or v.", "enum": ["u", "v"]},
                     "thick": {"description": "Where the moss is thickest, of the game's picture that way, 0 to 1.", "type": "number", "minimum": 0, "maximum": 1},
                     "edge": {"description": "Where it has run out, 0 to 1, apart from thick.", "type": "number", "minimum": 0, "maximum": 1}},
                 "required": ["way", "thick", "edge"], "additionalProperties": False},
    }, ["picture", "region", "model"])}}, []))


# ---- UI scenes and themes (port/src/ui/node/scene_document.cpp) ----

def _numbers(count, description):
    return {"description": description, "type": "array", "items": {"type": "number"}, "minItems": count, "maxItems": count}


UI_DEFS = {
    "ui_color": {"description": "A colour: one of the game's text colours by name, or 0-255 channels [r, g, b] or [r, g, b, a]; past 255, to 510, a red, green or blue brightens a picture (ColorAt).",
                 "anyOf": [{"enum": ["white", "gold", "yellow", "blue", "green", "grey"]},
                           {"type": "array", "items": {"type": "number", "minimum": 0, "maximum": 510}, "minItems": 3, "maxItems": 4}]},
    "ui_margins": {"description": "One number for every side, or [left, top, right, bottom] (MarginsAt).",
                   "anyOf": [{"type": "number"}, {"type": "array", "items": {"type": "number"}, "minItems": 4, "maxItems": 4}]},
    "ui_picture": {
        "description": "One of retail's pictures by its name in the texture manager, retail:<name>, or a pack's PNG or KTX2 by its path in the packs, drawn at its own size in pixels (PictureAt).",
        "anyOf": [
            {"type": "string", "pattern": "^retail:.+$"},
            {"allOf": [{"$ref": "#/$defs/pack_path"}, {"pattern": "\\.([pP][nN][gG]|[kK][tT][xX]2)$"}]},
        ],
    },
    "ui_action": {"description": "One action (ActionsAt): close the scene, open another in its place, set a quest's stage, set or clear a game flag (0 to 8191), play a sound by its theme name (menu_cursor, menu_confirm, menu_refuse).",
                  "anyOf": [{"const": "close"},
                            {"type": "object", "properties": {"open_scene": {"type": "string"}}, "required": ["open_scene"], "additionalProperties": False},
                            {"type": "object", "properties": {"quest_stage": {"type": "object", "properties": {"quest": {"type": "string"}, "stage": {"type": "string"}},
                                                                            "required": ["quest", "stage"], "additionalProperties": False}},
                             "required": ["quest_stage"], "additionalProperties": False},
                            {"type": "object", "properties": {"set_flag": {"type": "integer", "minimum": 0, "maximum": 8191}}, "required": ["set_flag"], "additionalProperties": False},
                            {"type": "object", "properties": {"clear_flag": {"type": "integer", "minimum": 0, "maximum": 8191}}, "required": ["clear_flag"], "additionalProperties": False},
                            {"type": "object", "properties": {"play_sound": {"type": "string"}}, "required": ["play_sound"], "additionalProperties": False}]},
    "ui_arg": {"description": "A value a text's %1... shows, read again each tick (ArgAt): a quest's stage, one of its numbers, the money, how many of an item the party carries, one of the game's 32 numbers.",
               "anyOf": [{"const": "money"},
                         {"type": "object", "properties": {"quest_stage": {"type": "string"}}, "required": ["quest_stage"], "additionalProperties": False},
                         {"type": "object", "properties": {"quest_var": {"type": "object", "properties": {"quest": {"type": "string"}, "var": {"type": "string"}}, "required": ["quest", "var"], "additionalProperties": False}},
                          "required": ["quest_var"], "additionalProperties": False},
                         {"type": "object", "properties": {"item_count": {"type": "string"}}, "required": ["item_count"], "additionalProperties": False},
                         {"type": "object", "properties": {"game_number": {"type": "integer", "minimum": 0, "maximum": 31}}, "required": ["game_number"], "additionalProperties": False}]},
    "ui_actions": {"description": "An action, or a list run in order.", "anyOf": [{"$ref": "#/$defs/ui_action"}, {"type": "array", "items": {"$ref": "#/$defs/ui_action"}}]},
    "ui_style": {"description": "A surface (StyleAt): a flat colour with a border, one of retail's window plates, a region of a retail picture as a nine-patch, or nothing; each with the margins its content keeps.",
                 "type": "object",
                 "properties": {
                     "flat": {"type": "object", "properties": {"background": {"$ref": "#/$defs/ui_color"}, "border_color": {"$ref": "#/$defs/ui_color"}, "border": {"$ref": "#/$defs/ui_margins"}}, "additionalProperties": False},
                     "retail_window": {"enum": ["blue_stone", "paper", "dark", "recessed"]},
                     "picture": {"$ref": "#/$defs/ui_picture"},
                     "region": _numbers(4, "The picture's region, x, y, width, height in texels; left out, all of it."),
                     "patch": {"$ref": "#/$defs/ui_margins"},
                     "tint": {"$ref": "#/$defs/ui_color"},
                     "empty": {"description": "No surface, only margins.", "type": "boolean"},
                     "margins": {"$ref": "#/$defs/ui_margins"}},
                 "oneOf": [{"required": ["flat"]}, {"required": ["retail_window"]}, {"required": ["picture"]}, {"required": ["empty"]}],
                 "additionalProperties": False},
    "ui_looks": {"description": "Looks under one theme type (ApplyLooks), each by name: colours (font_color...), constants (separation, row_height...), font sizes (font_size, a multiple of the font's own), fonts (a face of the game's), sounds (a theme sound name for an event: pressed, cursor...) and styles (panel, normal, hover, focus...).",
                 "type": "object",
                 "properties": {
                     "colors": {"type": "object", "additionalProperties": {"$ref": "#/$defs/ui_color"}},
                     "constants": {"type": "object", "additionalProperties": {"type": "number"}},
                     "font_sizes": {"type": "object", "additionalProperties": {"type": "number", "exclusiveMinimum": 0}},
                     "fonts": {"type": "object", "additionalProperties": {"enum": ["thin", "normal", "bold", "status", "title"]}},
                     "sounds": {"type": "object", "additionalProperties": {"type": "string"}},
                     "styles": {"type": "object", "additionalProperties": {"$ref": "#/$defs/ui_style"}}},
                 "additionalProperties": False},
    "ui_node": {"description": "A control (Builder::Build): its type, its place, its looks, its type's properties and its children, drawn after it in order.",
                "type": "object",
                "properties": {
                    "type": {"enum": ["control", "panel", "color_rect", "label", "texture_rect", "tile_map", "nine_patch", "button", "plate_button", "progress_bar", "item_list",
                                      "vbox", "hbox", "margin", "center", "panel_container", "grid", "scroll", "stone_banner", "caption_title", "divider", "menu_hand",
                                      "sprite_number", "game_draw", "scene"]},
                    "name": {"description": "Its name, for a path to it (\"board/choices/take\").", "type": "string"},
                    "children": {"type": "array", "items": {"$ref": "#/$defs/ui_node"}},
                    "preset": {"description": "Anchors from a preset; with size, it stands that big about its anchor.",
                               "enum": ["top_left", "top_right", "bottom_left", "bottom_right", "center_top", "center_bottom", "center_left", "center_right",
                                        "center", "full_rect", "top_wide", "bottom_wide", "left_wide", "right_wide"]},
                    "size": _numbers(2, "Its size, with preset or position."),
                    "offset": _numbers(2, "With preset: moves it by this much."),
                    "position": _numbers(2, "Its top left from its parent's, with size."),
                    "anchors": _numbers(4, "Its edges as shares of its parent's, left, top, right, bottom."),
                    "offsets": {"$ref": "#/$defs/ui_margins"},
                    "min_size": _numbers(2, "At least this big."),
                    "size_flags": {"type": "object", "properties": {axis: {"type": "array", "items": {"enum": ["fill", "expand", "shrink_begin", "shrink_center", "shrink_end"]}} for axis in ("h", "v")}, "additionalProperties": False},
                    "stretch_ratio": {"type": "number", "exclusiveMinimum": 0},
                    "grow": {"type": "object", "properties": {axis: {"enum": ["begin", "end", "both"]} for axis in ("h", "v")}, "additionalProperties": False},
                    "visible": {"type": "boolean"},
                    "modulate": {"$ref": "#/$defs/ui_color"},
                    "theme_type": {"description": "A theme type its looks are found under before its own (a variation).", "type": "string"},
                    "clip": {"description": "Its children clipped to it.", "type": "boolean"},
                    "filter": {"enum": ["nearest", "linear"]},
                    "mouse": {"enum": ["stop", "pass", "ignore"]},
                    "focus": {"description": "Whether it takes focus from the pad and the mouse.", "type": "boolean"},
                    "focused": {"description": "Whether it has focus as the scene opens.", "type": "boolean"},
                    "looks": {"$ref": "#/$defs/ui_looks"},
                    "text": {"description": "A text's name in the document's text.", "type": "string"},
                    "args": {"description": "The values its text's %1, %2... show, kept to them each tick.", "type": "array", "items": {"$ref": "#/$defs/ui_arg"}},
                    "align": {"description": "A label's or button's text across (left, center, right); a box's children along it (begin, center, end).", "enum": ["left", "center", "right", "begin", "end"]},
                    "valign": {"enum": ["top", "center", "bottom"]},
                    "autowrap": {"type": "boolean"},
                    "line_spacing": {"type": "number"},
                    "picture": {"$ref": "#/$defs/ui_picture"},
                    "region": _numbers(4, "The picture's region, x, y, width, height in texels."),
                    "stretch": {"description": "How a texture rect's picture fills it: stretched, at its own size (top left or in the middle), as large as fits, or tiled from the top left (a region at least 4 texels each way).",
                                "enum": ["scale", "keep", "keep_centered", "keep_aspect_centered", "tile"]},
                    "turn": {"description": "A texture rect's picture turned about a point of it, from its top left, by an angle in radians, through one of retail's turned sprites; not with a call or a shade.",
                             "type": "object",
                             "properties": {"pivot": _numbers(2, "The point, from its top left."), "angle": {"type": "number"},
                                            "call": {"description": "Which turned sprite: the menus' (as painted, opaque), the Georama editor's, or the events' pictures'.", "enum": ["menu", "georama", "event"]}},
                             "required": ["pivot"], "additionalProperties": False},
                    "sheet_columns": {"description": "How many tiles stand beside each other in a tile map's picture, from its region, the first.", "type": "integer", "minimum": 1},
                    "cell": _numbers(2, "How big a tile map's cells are drawn; left out, as big as its region."),
                    "expand": {"type": "boolean"},
                    "patch": {"$ref": "#/$defs/ui_margins"},
                    "draw_center": {"type": "boolean"},
                    "color": {"$ref": "#/$defs/ui_color"},
                    "min": {"type": "number"}, "max": {"type": "number"}, "value": {"type": "number"}, "vertical": {"type": "boolean"},
                    "items": {"type": "array", "items": {"type": "object", "properties": {"text": {"type": "string"}, "disabled": {"type": "boolean"}, "on_activated": {"$ref": "#/$defs/ui_actions"}},
                                                         "required": ["text"], "additionalProperties": False}},
                    "select": {"type": "integer", "minimum": 0},
                    "columns": {"type": "integer", "minimum": 1, "maximum": 64},
                    "follow_focus": {"type": "boolean"},
                    "plate": {"description": "A plate button's surface.", "enum": ["terracotta", "amber_gold", "stone_green", "slate_blue"]},
                    "thin": {"description": "A plate button lettered as the menus' narrow painted plates are.", "type": "boolean"},
                    "brightness": {"description": "How bright a plate button's or a stone banner's art is drawn, 1 as painted, to 2.", "type": "number", "minimum": 0, "maximum": 2},
                    "lit": {"description": "A plate button lit from below, as a plate chosen and waiting is.", "type": "boolean"},
                    "title_color": {"description": "A stone banner's title's colour.", "enum": ["white", "gold", "yellow", "blue", "green", "grey"]},
                    "title_scale": {"description": "A stone banner's title's size.", "type": "number", "exclusiveMinimum": 0},
                    "letters": _numbers(4, "A caption title's letters' span of its painted picture, left, top, right, bottom, which its text is stretched over."),
                    "space": {"description": "A caption title's space between letters.", "type": "number"},
                    "hand_offset": _numbers(2, "Where the hand stands from the focused control's top left."),
                    "disabled": {"type": "boolean"},
                    "on_pressed": {"$ref": "#/$defs/ui_actions"},
                    "bind": {"description": "Properties kept to values the screen showing it publishes, by name (Builder::BindOne): visible, position, rect, width, alpha, "
                                            "modulate, draw (the game's own drawing at its place); region, picture, frame, rows, flip_h, flip_v, fade (how much shows along its top edge and its bottom one, 0 to 1), angle and pivot (of one with a turn) on a texture_rect; tiles on a tile_map (which tile stands in each cell, the screen's to say); number, picture, frame, rows "
                                            "on a sprite_number; color on a color_rect, left and right (its sides' colours) on one with a shade; text on a label or a caption title; text and brightness on a plate button or stone banner, lit on a plate button. One with no value keeps what the document gives it.",
                             "type": "object",
                             "propertyNames": {"enum": ["visible", "position", "rect", "width", "alpha", "modulate", "draw", "region", "picture", "frame", "rows", "flip_h", "flip_v", "fade", "angle", "pivot", "tiles", "number", "color", "left", "right", "text", "brightness", "lit"]},
                             "additionalProperties": {"type": "string", "minLength": 1}},
                    "repeat": {"description": "Built max times, the i-th step times i from the first, its values under <over>.<i>.; as many shown as the value over says "
                                              "(Builder::Repeat).",
                               "type": "object",
                               "properties": {"over": {"type": "string", "minLength": 1}, "max": {"type": "integer", "minimum": 1, "maximum": 256},
                                              "step": _numbers(2, "How far each stands from the one before.")},
                               "required": ["over", "max"], "additionalProperties": False},
                    "scene": {"description": "With type scene: another ui_scene's ID, placed here as a part (Builder::Part).", "type": "string", "pattern": "^[a-z0-9_:]+$"},
                    "values": {"description": "With type scene: the name the part's values stand under (money: its amount as money.amount).", "type": "string", "minLength": 1},
                    "digits": _numbers(4, "A sprite number's 0 in its picture, x, y, width, height in texels, the other digits after it."),
                    "overlap": {"description": "How far a sprite number's digits stand into each other, in pixels.", "type": "integer"},
                    "rows": _numbers(2, "The screen's rows a texture rect or sprite number is drawn between, top and bottom: cut at them, drawn whole when wholly outside."),
                    "shade": {"description": "A colour at each side of a texture rect or a color rect, [left, right], {top, bottom} or its four corners' ([top left, top right, bottom left, bottom right]), times its modulate, shading between them; not with a texture rect's call or a color rect's color or box.",
                              "anyOf": [{"type": "array", "items": {"$ref": "#/$defs/ui_color"}, "minItems": 2, "maxItems": 2},
                                        {"type": "array", "items": {"$ref": "#/$defs/ui_color"}, "minItems": 4, "maxItems": 4},
                                        {"type": "object", "properties": {"top": {"$ref": "#/$defs/ui_color"}, "bottom": {"$ref": "#/$defs/ui_color"}},
                                         "required": ["top", "bottom"], "additionalProperties": False},
                                        {"description": "Four corners' colours, and which diagonal a picture's two triangles meet along: rising, from bottom left to top right, or falling.",
                                         "type": "object", "properties": {"corners": {"type": "array", "items": {"$ref": "#/$defs/ui_color"}, "minItems": 4, "maxItems": 4}, "diagonal": {"enum": ["rising", "falling"]}},
                                         "required": ["corners"], "additionalProperties": False}]},
                    "box": {"description": "A color rect filled through retail's fill box, as its menus' fades are (Canvas::DrawRectBox), at whole pixels.", "type": "boolean"},
                    "frame_step": _numbers(2, "A strip of pictures: how far, in texels, a texture rect's region, or a sprite number's 0, moves for each frame."),
                    "frame": {"description": "How many frame_steps a texture rect's region, or a sprite number's 0, is moved by.", "type": "integer"},
                    "call": {"description": "Which of retail's sprite calls a texture rect or sprite number is drawn through, as retail drew it (Canvas::DrawTextureAs).",
                             "enum": ["menu", "menu_coloured", "plain"]},
                    "flip": {"description": "A texture rect drawn mirrored: h left to right, v upside down.", "type": "array", "items": {"enum": ["h", "v"]}, "uniqueItems": True},
                    "number": {"description": "A sprite number's number.", "type": "integer"}},
                "required": ["type"], "additionalProperties": False},
}

add(gameplay(
    "ui_theme", "Noktus UI theme",
    "gameplay/ui/themes/<id>.json: looks over the retail theme, by theme type (ParseTheme). A scene names one by its ID. docs/UI_FRAMEWORK.md, \"Scenes from packs\".",
    {"id": {"description": "The theme's ID, in the pack's namespace.", "type": "string", "pattern": "^[a-z0-9_:]+$"},
     "types": {"description": "Looks by theme type (Label, Button, Panel, ItemList, PlateButton, or a variation a scene's control names).", "type": "object", "additionalProperties": {"$ref": "#/$defs/ui_looks"}}},
    ["id", "types"], defs=UI_DEFS))

add(gameplay(
    "ui_scene", "Noktus UI scene",
    "gameplay/ui/scenes/<id>.json: a tree of controls with its texts and the actions its buttons and lists run (ParseScene, BuildScene). docs/UI_FRAMEWORK.md, \"Scenes from packs\".",
    {"id": {"description": "The scene's ID, in the pack's namespace.", "type": "string", "pattern": "^[a-z0-9_:]+$"},
     "theme": {"description": "A ui_theme's ID, or retail, the game's own menus' look (retail_once: the same, each label's text laid out once for the run); left out, the port's screens' theme.", "type": "string"},
     "text": {"description": "Each text's name and its English; its key is ui.<id>.<name>, ':' as '.', or the key given, of words the game has already.", "type": "object",
              "additionalProperties": {"anyOf": [{"type": "string"}, {"type": "object", "properties": {"key": {"type": "string", "minLength": 1}, "text": {"type": "string"}}, "required": ["key", "text"], "additionalProperties": False}]}},
     "root": {"$ref": "#/$defs/ui_node"},
     "journal": {"description": "Makes the scene a page of the journal (the battle menu's Journal), listed after the game's own pages under its label, at most four packs' pages, by ID. It runs with the pad and the mouse; Cancel that nothing on it takes, or a close action, goes back to the list. Not with hud.",
                 "type": "object", "properties": {"label": {"description": "The text the category is listed as, by its name in the document's text.", "type": "string"}},
                 "required": ["label"], "additionalProperties": False},
     "hud": {"description": "Shows the scene over play, taking no input (DrawHud): where (town, dungeon; left out, both) and when (while a quest is at one of some stages; left out, always). It keeps to the window's edge its place is nearest.",
             "type": "object",
             "properties": {"where": {"type": "array", "items": {"enum": ["town", "dungeon"]}, "minItems": 1, "uniqueItems": True},
                            "when": {"type": "object", "properties": {"quest": {"type": "string"}, "stages": {"type": "array", "items": {"type": "string"}, "minItems": 1}},
                                     "required": ["quest", "stages"], "additionalProperties": False}},
             "additionalProperties": False}},
    ["id", "root"], defs=UI_DEFS))


# ---- the packs' own files ----

FOLDER_NAME = {"description": "One folder name: no /, \\ or :, not . or .. (vfs::SafeRelative).", "type": "string", "pattern": "^(?!\\.\\.?$)[^/\\\\:]+$"}

add(document("datapacks", "Noktus datapack load order",
    "datapacks/datapacks.json beside the data folder: the active packs, later ones winning (datapacks::ReadConfig, port/src/platform/datapacks.cpp). A bad file disables every pack; a listed pack that is missing is skipped. Without one the game's own list, assets/datapacks/datapacks.json, is used. A player's list also turns on the game's defaults it hasn't been offered (defaults_seen; noktus/pack_list.hpp).",
    {
        "type": "object",
        "properties": {
            "schema_version": {"description": "Must be 1.", "const": 1},
            "load_order": {"description": "Pack folder names, lowest priority first.", "type": "array", "items": FOLDER_NAME},
            "defaults_seen": {"description": "The game's defaults (its own list's load_order) this list has been offered, which the launcher records as it saves the list: a default it names that load_order doesn't stays off. A list without it has been offered the defaults the game's own list names in defaults_seen_by_older_lists, or every default if it names none.", "type": "array", "items": FOLDER_NAME},
            "defaults_seen_by_older_lists": {"description": "The game's own list only (assets/datapacks/datapacks.json): the defaults a player's list without defaults_seen has been offered; without it, every default. A player's list is given the rest once, turned on before its own.", "type": "array", "items": FOLDER_NAME},
            "renamed": {"description": "The game's own list only: packs it has renamed, each old folder name to its new one. A player's list naming the old one, in load_order or defaults_seen, reads as naming the new one, in its place (noktus::packs::WithRenames).", "type": "object", "propertyNames": {"pattern": FOLDER_NAME["pattern"]}, "additionalProperties": FOLDER_NAME},
        },
        "required": ["schema_version", "load_order"],
        "additionalProperties": False,
    }))
PACK_PATH = {"description": "A path in the pack, relative to its folder, / between folders (vfs::SafeRelative).", "type": "string", "pattern": "^(?!/)(?!.*(^|/)\\.\\.?(/|$))[^\\\\:]+$", "minLength": 1}
add(document("copies", "Noktus datapack copies",
    "<pack>/copies.json: each file of the pack that also stands at other paths, as the same picture's copies in other areas' folders, so the pack holds it once (datapacks::AddCopies, port/src/platform/datapacks.cpp; docs/PC.md, \"Game data\"). A copy is found as the file itself, unless the pack holds a file there of its own; a higher pack's file at that path wins over it, as over a file. What can't be used is said and skipped.",
    {
        "type": "object",
        "properties": {
            "schema_version": {"description": "Must be 1.", "const": 1},
            "kind": {"description": "Must be copies.", "const": "copies"},
            "copies": {"description": "Each file of the pack, by its path, to the other paths it stands at.", "type": "object",
                       "propertyNames": {"pattern": PACK_PATH["pattern"]}, "additionalProperties": {"type": "array", "items": PACK_PATH, "uniqueItems": True}},
        },
        "required": ["schema_version", "kind", "copies"],
        "additionalProperties": False,
    }))
VERSION = {"description": "A semantic version, as 1.2.0 or 1.2.0-rc.1 (noktus::packs::CompareVersions).", "type": "string", "pattern": "^[0-9]+(\\.[0-9]+)*([-+][0-9A-Za-z.+-]+)?$"}
RANGE = {"description": "A version range: comparisons separated by spaces, each >=, >, <=, < or = before a version, all of which must hold; a version alone means that version or later; empty for any (noktus::packs::InRange).",
         "type": "string", "pattern": "^ *$|^ *(>=|<=|>|<|=)?[0-9][0-9A-Za-z.+-]*( +(>=|<=|>|<|=)?[0-9][0-9A-Za-z.+-]*)* *$"}
PACK_ID = {"description": "Lower-case letters, digits and underscores (noktus::packs::ValidPackId).", "type": "string", "pattern": "^[a-z0-9_]+$"}
add(document("modpack", "Noktus datapack manifest",
    "<pack>/modpack.json: who the pack is and what it needs (noktus::packs::ReadManifest, include/noktus/pack_manifest.hpp; docs/DOCUMENTS.md, \"Packs\"). The game and the launcher read it alike: a pack whose dependencies fail isn't loaded, nor one needing it; of two incompatible packs the earlier in the load order gives way; anything else wrong is said and the pack loads. Version 1 (name, version, author, description) still reads; a folder without one is a pack named after its folder.",
    {
        "type": "object",
        "properties": {
            "schema_version": {"description": "2; 1 still reads (without the fields from id on).", "enum": [1, 2]},
            "kind": {"const": "datapack"},
            "id": {**PACK_ID, "description": "The pack's ID: lower-case letters, digits and underscores; its folder's name when left out. Its items' IDs are best in the same namespace."},
            "name": {"type": "string", "minLength": 1, "description": "Shown on the launcher's Mods page; the folder's name when left out."},
            "description": {"type": "string"},
            "version": VERSION,
            "author": {"type": "string"},
            "api": {"description": "The mod API it was made for; this version serves 1 (noktus::packs::kModApi). A later one is said, and the pack loads.", "type": "integer", "minimum": 1},
            "game": {**RANGE, "description": "The game versions it was made for, a range: shown, and said when the game is outside it; the pack loads."},
            "dependencies": {"description": "Packs it needs, may use (optional) or can't run with (incompatible). A required one that isn't on, isn't loaded, or is outside its range keeps the pack from loading; an unreadable required one too.",
                             "type": "array", "items": {
                "type": "object",
                "properties": {
                    "id": PACK_ID,
                    "version": RANGE,
                    "optional": {"description": "Used when it's on, and fine without it.", "type": "boolean", "default": False},
                    "incompatible": {"description": "Can't run with it: of the two, the earlier in the load order isn't loaded.", "type": "boolean", "default": False},
                },
                "required": ["id"],
                "not": {"properties": {"optional": {"const": True}, "incompatible": {"const": True}}, "required": ["optional", "incompatible"]},
                "additionalProperties": False,
            }},
            "load_after": {"description": "Packs it goes after when they're on, without needing them; one before it is said, with where to move it.", "type": "array", "items": PACK_ID},
            "settings": {"description": "Kept for the pack settings to come; read without a word, for now unused."},
        },
        "required": ["schema_version", "kind"],
        "additionalProperties": False,
    }))
add(document("mod_report", "Noktus mod report",
    "<save>/mod_report.json: what the game found in the packs as it last started (platform/mod_report.cpp; docs/DOCUMENTS.md, \"What is reported\"), written by the game for the launcher and tools. Not a pack's file.",
    {
        "type": "object",
        "properties": {
            "schema_version": {"const": 1},
            "kind": {"const": "mod_report"},
            "order": {"description": "The packs switched on and found, by folder, in datapacks.json's order (the later winning), loaded or not.", "type": "array", "items": {"type": "string"}},
            "entries": {"type": "array", "items": {
                "type": "object",
                "properties": {
                    "kind": {"description": "problem (something a pack holds that couldn't be used, or was left out), refused (a pack not loaded) or conflict (two packs set one thing, the later winning).", "enum": ["problem", "refused", "conflict"]},
                    "source": {"description": "The file or pack it is about, as the log names it; for a conflict, the winner's.", "type": "string"},
                    "message": {"type": "string"},
                    "part": {"description": "A conflict's: what both set, as \"vanilla:bread vol\" or a file's path in the packs.", "type": "string"},
                    "values": {"description": "A conflict's: each pack's, the earlier first, the winner last; value null for a file or an addition to a list.", "type": "array", "items": {
                        "type": "object", "properties": {"source": {"type": "string"}, "value": {}}, "required": ["source", "value"], "additionalProperties": False}},
                },
                "required": ["kind", "source", "message"],
                "additionalProperties": False,
            }},
        },
        "required": ["schema_version", "kind", "order", "entries"],
        "additionalProperties": False,
    }))

S16_PATTERN = "-?0*(?:[0-9]{1,4}|[12][0-9]{4}|3[01][0-9]{3}|32[0-6][0-9]{2}|327[0-5][0-9]|3276[0-7])|-0*32768"
add(document("lang", "Noktus language file",
    "lang/<language>.json in a pack, beside the game or in the save folder: text by key (LocalizeParse, port/src/localize/localize.cpp). A key ending in a number is a message: the message file's key, a dot and an s16 id. Any other key is one of the port's own strings (options.*, quest.<id>.<name>...). A file that cannot be read is left out whole.",
    {
        "type": "object",
        "propertyNames": {
            "description": "A message key (file key, a dot, an s16 id) or a string key whose last part is not a number.",
            "pattern": f"^(?:.+\\.(?:{S16_PATTERN})|(?:.*\\.)?(?:-|(?![-0-9]+$)[^.]*))$",
        },
        "additionalProperties": {"type": "string", "description": "UTF-8 text. \\n breaks a line, {{ is a {, control codes are in braces: {page}, {cyan}...{/color}, %1 for an argument (docs/LOCALIZATION.md)."},
    }))
add(document("lang_patches", "Noktus language patches",
    "lang/patches/*.json beside the game or in the save folder (not in packs): changes to the disc's messages (LocalizeParsePatches).",
    {
        "type": "object",
        "properties": {"patches": {"type": "array", "items": {
            "type": "object",
            "properties": {
                "file": {"description": "The path the game loads (dun/script/d01/d01_3.mes) or the message file's key.", "type": "string"},
                "id": {"description": "The message id, an s16.", "type": "integer", "minimum": -32768, "maximum": 32767},
                "original": {"description": "FNV-1a 64 hash of the disc's message as 16 hex digits; the patch applies only when it matches.", "type": "string", "pattern": "^[0-9a-f]{16}$"},
                "text": {"description": "Replaces the message whole.", "type": "string"},
                "replace": {"description": "[find, with] pairs, find not empty.", "type": "array", "minItems": 1, "items": {"type": "array", "prefixItems": [{"type": "string", "minLength": 1}, {"type": "string"}], "minItems": 2, "maxItems": 2}},
            },
            "required": ["file", "id"],
            "oneOf": [{"required": ["text"]}, {"required": ["replace"]}],
            "additionalProperties": False,
        }}},
        "required": ["patches"],
        "additionalProperties": False,
    }))

# ---- config.json (port/src/platform/config.cpp Apply) ----


def any_case(value):
    return "".join(f"[{c.lower()}{c.upper()}]" if c.isalpha() else re.escape(c) for c in value)


def ci_enum(values, description, default=None):
    """A string the reader lower-cases before it compares: the enum for completion, any case accepted."""
    schema = {
        "description": (description + " Read in any case.").strip(),
        "anyOf": [{"enum": values}, {"type": "string", "pattern": "^(?:" + "|".join(any_case(v) for v in values) + ")$"}],
    }
    if default is not None:
        schema["default"] = default
    return schema


BOOL = {"type": "boolean"}


def b(description, default=None):
    schema = {"type": "boolean", "description": description}
    if default is not None:
        schema["default"] = default
    return schema


def positive(description):
    return {"type": "number", "exclusiveMinimum": 0, "description": description}


SHADOW = {"description": "Percent, rounded to a step of 5 and clamped to 0 to 100; older files' \"soft\" (50) and \"deep\" (100) are read too.", "anyOf": [{"type": "number", "minimum": 0, "maximum": 100}, {"enum": ["soft", "deep"]}]}
config_sections = {
    "game": {
        "tick_rate": positive("Ticks a second, above 0."),
        "debug_mode": b("", False),
        "qte_always_win": b("", False),
        "element_quick_select": b("", False),
        "swap_keeps_lock_on": b("", False),
        "autosave": b("", True),
        "text_wipe": b("The developer text comparison tool.", False),
        "language": ci_enum(["ask", "english", "francais", "deutsch", "italiano", "espanol"], "ask, or a language's name.", "ask"),
        "save_cursor_position": b("", True),
        "message_speed": ci_enum(["normal", "fast"], "", "normal"),
        "clock": b("", True),
        "time_speed": ci_enum(["normal", "fast"], "", "normal"),
        "map": {"description": "The dungeon map's density, 1 to 3; 0 hides it.", "type": "integer", "minimum": 0, "maximum": 3, "default": 2},
        "enemy_damage": b("", True),
        "player_damage": b("", True),
        "enemy_hp": b("", True),
        "names": b("", True),
    },
    "video": {
        "text_shadow": {**SHADOW, "default": 50},
        "glyph_shadow": {**SHADOW, "default": 25},
        "name_shadow": {**SHADOW, "default": 50},
        "floor_shadow": {**SHADOW, "default": 50},
        "boss_shadow": {**SHADOW, "default": 50},
        "present_mode": ci_enum(["fifo", "mailbox", "immediate"], ""),
        "interpolation": b("", True),
        "max_fps": {"type": "number", "minimum": 0, "description": "0 or more."},
        "width": {"type": "integer", "minimum": 0, "maximum": 2147483647},
        "height": {"type": "integer", "minimum": 0, "maximum": 2147483647},
        "fullscreen": BOOL,
        "render_height": {"type": "integer", "minimum": 0, "maximum": 100000, "default": 0},
        "aspect": ci_enum(["auto", "4:3"], "", "auto"),
        "ui_scale": {"type": "number", "minimum": 0.25, "maximum": 4, "default": 1},
        "render_scale": {"type": "number", "minimum": 0.25, "maximum": 1, "default": 1, "description": "Of the window's size."},
        "show_fps": BOOL,
        "fps_detail": ci_enum(["fps", "ticks", "all"], ""),
        "detail_distance": {"type": "number", "minimum": 0, "default": 0, "description": "0 for no limit."},
        "shadow_distance": {"type": "number", "minimum": 0, "default": 0, "description": "0 for no limit."},
        "anisotropy": {"enum": [0, 2, 4, 8, 16], "default": 16},
        "anti_aliasing": ci_enum(["off", "smaa", "taa", "smaa_t2x"], "smaa_t2x, dropped, reads as smaa.", "smaa"),
        "supersampling": {"enum": [1, 2, 4], "default": 1},
        "hdr": ci_enum(["off", "hdr10", "scrgb"], "", "off"),
        "hdr_paper_white": {"type": "integer", "minimum": 0, "maximum": 10000, "default": 0, "description": "Nits; 0 asks the system."},
        "hdr_peak": {"type": "integer", "minimum": 0, "maximum": 10000, "default": 0, "description": "Nits; 0 asks the system."},
        "soft_focus": b("", True),
        "cloth": ci_enum(["original", "enhanced"], "", "enhanced"),
        "high_detail_meshes": b("The High Detail Meshes pack's models in place of the game's own (its plants, docs/VEGETATION.md); false draws the game's own at once. Without the pack on, nothing changes.", True),
        "vegetation": {**ci_enum(["original", "enhanced", "generated"], "Older files' high_detail_meshes, read where it isn't given: enhanced (or generated, earlier still) is true, original false.", "enhanced"), "deprecated": True},
        "cloth_enhanced_once": b("Written by the game: a file without it was saved before Enhanced cloth became the default, and has cloth turned to enhanced once (ConfigParse)."),
        "pack_textures": ci_enum(["full", "game"], "Packs' textures at the detail they give (full) or at the game's own size (game).", "full"),
        "reflections": ci_enum(["screen", "planar"], "", "planar"),
        "shadow_quality": ci_enum(["low", "medium", "high", "ultra"], "", "high"),
        "surface_detail": b("The world's surfaces drawn with their normal and occlusion maps.", True),
        "grass": b("Ground grass on the towns' grass (docs/GRASS.md). A file without it takes the Quality preset its other rows match (ConfigParse).", True),
        "vegetation_distance": ci_enum(["near", "medium", "far"], "How far round the player the grass is full, and how far it reaches.", "medium"),
        "ambient_occlusion": b("", True),
        "lights": {"enum": [32, 64, 128, 256], "default": 256},
        "water": ci_enum(["original", "real"], "", "real"),
        "glow": b("", True),
        "quality_settled": b("", True),
        "text_font": {"deprecated": True, "description": "Obsolete; read and ignored."},
        "render_thread": {"deprecated": True, "description": "Of a renderer that has gone; read and ignored."},
        "renderer": {"deprecated": True, "description": "Of a renderer that has gone; read and ignored."},
        "vsync": {"deprecated": True, "type": "boolean", "description": "Older files: true is present_mode fifo, false immediate."},
    },
    "audio": {
        "master_volume": {"type": "number", "minimum": 0, "maximum": 1, "description": "Clamped to 0 to 1."},
        "sound": {"description": "stereo, mono (in any case), 5.1, 7.1, or older files' surround (5.1).", "anyOf": [{"enum": ["stereo", "mono", "5.1", "7.1", "surround"]}, {"type": "string", "pattern": "^(?:" + any_case("stereo") + "|" + any_case("mono") + ")$"}]},
        "soundtrack": ci_enum(["ps2", "custom"], ""),
        "interpolation": ci_enum(["ps2", "cubic"], "", "cubic"),
        "surround": {"deprecated": True, "type": "boolean", "description": "Older files; sound now takes 5.1."},
    },
    "input": {
        "mouse_sensitivity": positive("Above 0."),
        "stick_sensitivity": positive("Above 0."),
        "stick_invert_x": BOOL,
        "stick_invert_y": BOOL,
        "dead_zone": ci_enum(["axial", "radial"], "", "radial"),
        "dead_zone_size": {"type": "number", "minimum": 0, "maximum": 0.4, "description": "The share of a stick's travel the game doesn't read (0.15 by default; retail's was about 0.29)."},
        "gyro": ci_enum(["off", "always", "first_person", "held"], ""),
        "gyro_sensitivity": positive("Above 0."),
        "gyro_invert_x": BOOL,
        "gyro_invert_y": BOOL,
        "mouse_invert_y": BOOL,
        "mouse_capture": BOOL,
        "mouse_zoom": BOOL,
        "touchpad": BOOL,
        "touchpad_sensitivity": positive("Above 0."),
        "lightbar": BOOL,
        "rumble_strength": {"type": "number", "minimum": 0, "maximum": 1},
        "glyphs": {"enum": ["new", "original"], "description": "Case-sensitive."},
        "glyph_device": {"enum": ["auto", "ps3", "ps4", "ps5", "ps5color", "xbox", "switch", "steamdeck", "steamcontroller", "keyboard"], "description": "Case-sensitive."},
        "mouse_camera_return": {"type": "number", "minimum": 0, "maximum": 1, "default": 0.2, "description": "0 holds height, 1 is retail's rate."},
        "mouse_release": {"description": "A key or a list of keys.", "anyOf": [{"type": "string"}, {"type": "array", "items": {"type": "string"}}]},
        "vibration": b("", True),
        "bindings": {"description": "Action (lower-cased) to a key or a list of keys; one that is neither is ignored.", "type": "object", "additionalProperties": {"anyOf": [{"type": "string"}, {"type": "array", "items": {"type": "string"}}]}},
    },
    "discord": {"rich_presence": b("", True)},
}
for section in config_sections.values():
    for key, value in section.items():
        if not value.get("description"):
            value.pop("description", None)
add(document("config", "Noktus config.json",
    "config.json in the save folder: the game's settings, section.key (ConfigParse and Apply, port/src/platform/config.cpp). Comments are allowed. A value the game cannot read is reported (\"config.json: ignoring ...\") and the default kept.",
    {
        "type": "object",
        "properties": {name: {"type": "object", "properties": keys, "additionalProperties": False} for name, keys in config_sections.items()},
        "additionalProperties": False,
    }))
add(document("soundtrack", "Noktus custom soundtrack",
    "soundtrack/soundtrack.json beside the game: recordings that play in place of sequences by name (ReadMapping, port/src/sound/soundtrack.cpp). Comments are allowed; an entry that cannot be read is reported and left out.",
    {
        "type": "object",
        "properties": {
            "version": {"const": 1},
            "overrides": {"description": "Sequence name to recording.", "type": "object", "additionalProperties": {
                "type": "object",
                "properties": {
                    "file": {"description": "The recording, relative to the soundtrack folder.", "type": "string"},
                    "gain": {"type": "number", "default": 1},
                    "loop": {"type": "boolean", "default": True},
                    "loop_start": {"type": "number", "default": 0, "description": "Seconds."},
                    "loop_end": {"type": "number", "default": 0, "description": "Seconds."},
                },
                "required": ["file"],
                "additionalProperties": False,
            }},
        },
        "required": ["version", "overrides"],
        "additionalProperties": False,
    }))

# ---- published sound (port/src/sound/published.cpp) ----


def sound(kind, title, description, properties, required=()):
    body = {
        "type": "object",
        "properties": {"schema_version": {"description": "The converter writes 1; the reader does not look at it.", "const": 1}, "kind": {"const": kind, "description": f"Must be {kind}; a file of another kind is reported and the next candidate, or the disc's own, plays."}, **properties},
        "required": ["kind", *required],
        "additionalProperties": False,
    }
    return document(kind, title, description, body)


def num(default, description=""):
    schema = {"type": "integer", "default": default}
    if description:
        schema["description"] = description
    return schema


IGNORED = {"description": "Written by the converter; the reader does not read it."}
add(sound("sound_pack", "Noktus published sound pack",
    "<pack path>.sound.json (sound/set/snd0.sound.json...): a sound pack's load lists (sound::FindList). Looked for in the active packs first, then the data.",
    {"lists": {"type": "array", "items": {
        "type": "object",
        "properties": {
            "name": {"type": "string", "description": "The load list's member name, such as snd0.txt (matched case-insensitively)."},
            "config": {"description": "The list's .cfg settings, or null for none; a command the .cfg lacks reads 0.", "anyOf": [{"type": "null"}, {"type": "object", "properties": {k: num(0) for k in ("reverb_mode", "reverb_depth", "se_table", "se_table_type")}, "additionalProperties": False}]},
            "load": {"type": "array", "items": {
                "type": "object",
                "properties": {
                    "member": {"type": "string", "description": "The bank (.hd) or sequence (.sq) member, case-insensitive."},
                    "slot": IGNORED,
                    "bank": {"type": "string", "description": "Path in the data of the bank's bank.json."},
                    "sequence": {"type": "string", "description": "Path in the data of the sequence's document."},
                },
                "required": ["member"],
                "oneOf": [{"required": ["bank"]}, {"required": ["sequence"]}],
                "additionalProperties": False,
            }},
        },
        "required": ["name"],
        "additionalProperties": False,
    }}}, ["lists"]))
add(sound("bank", "Noktus published sound bank",
    "sound/banks/<member>-<hash>.sound/bank.json: one HD/BD bank (NoktusBankFromJson). A value of the wrong type makes the bank unusable and the pack's own plays; an integer field that is not an integer takes its default.",
    {
        "programs": {"type": "array", "items": {
            "type": "object",
            "properties": {
                "present": {"type": "boolean", "default": False, "description": "An absent program's other fields are not read."},
                "transpose": num(0), "detune": num(0), "volume": num(128), "pan": num(64),
                "splits": {"type": "array", "items": {"type": "object", "properties": {
                    "key_low": num(0), "key_high": num(127), "sample_set": num(-1), "transpose": num(0), "detune": num(0),
                    "volume": num(128), "pan": num(64), "bend_low": num(0), "bend_high": num(0),
                }, "additionalProperties": False}},
            },
            "additionalProperties": False,
        }},
        "sample_sets": {"type": "array", "items": {"type": "object", "properties": {
            "vel_low": num(0), "vel_high": num(127), "vel_curve": num(0),
            "samples": {"type": "array", "items": {"type": "integer"}, "description": "Sample indices; a non-integer reads -1."},
        }, "additionalProperties": False}},
        "samples": {"type": "array", "items": {"type": "object", "properties": {
            "vag": num(-1, "Index in vags."), "base_note": num(60), "detune": num(0), "volume": num(128), "pan": num(64),
            "adsr1": num(255), "adsr2": num(0), "spu_attr": num(15, "Without one, heard dry and in the reverb."), "vel_low": num(0), "vel_high": num(127),
        }, "additionalProperties": False}},
        "vags": {"type": "array", "items": {
            "type": "object",
            "properties": {
                "wav": {"description": "A 16-bit mono WAV, a path in the data: not absolute, no .. (a bad one makes the bank unusable).", "type": "string", "pattern": "^(?![/\\\\])(?![A-Za-z]:)(?!(.*[/\\\\])?\\.\\.([/\\\\]|$)).+$"},
                "attr": IGNORED,
                "loop_start": {"type": "integer", "minimum": 0, "default": 0, "description": "Sample where the loop starts, below loop_end."},
                "loop_end": {"type": "integer", "minimum": 1, "description": "Sample where the waveform ends, above 0 and within the WAV."},
                "loops": {"type": "boolean", "default": False},
            },
            "required": ["wav", "loop_end"],
            "additionalProperties": False,
        }},
    }))
add(sound("sequence", "Noktus published sequence",
    "<pack>.sound/sequences/<member>.json: an SQ sequence's songs (NoktusSequenceFromJson). A malformed event makes the sequence unusable and the pack's own plays.",
    {"songs": {"type": "array", "items": {
        "type": "object",
        "properties": {
            "division": {"description": "Ticks a quarter note, above 0; 480 if left out.", "type": "integer", "minimum": 1, "default": 480},
            "events": {"type": "array", "items": {
                "type": "object",
                "properties": {
                    "delta": {"description": "Ticks since the last event, a whole number 0 or more.", "type": "integer", "minimum": 0},
                    "kind": {"description": "channel, meta (only tempo, meta 81, is played) or end. Other kinds are skipped, their time carried over.", "enum": ["channel", "meta", "end"]},
                    "status": {"type": "integer", "description": "A channel message's status byte."},
                    "data": {"type": "array", "minItems": 1, "items": {"type": "integer"}, "description": "One data byte or two (masked to 7 bits)."},
                    "meta": {"type": "integer", "description": "The meta event's type; 81 (0x51) is tempo."},
                    "payload": {"type": "array", "items": {"type": "integer"}, "description": "A tempo's three bytes."},
                },
                "additionalProperties": False,
            }},
        },
        "additionalProperties": False,
    }}}, ["songs"]))
add(sound("sequence_volumes", "Noktus sequence volumes",
    "sound/tbl/sqtbl.json: each sequence's default volume (sound::SequenceVolumes). Rows without a string name are skipped. docs/AUDIO_FRAMEWORK.md gives the table 400 rows at most.",
    {"rows": {"type": "array", "maxItems": 400, "items": {"type": "object", "properties": {"name": {"type": "string", "description": "The sequence's member name, such as b01a_a.sq."}, "volume": num(0)}, "required": ["name"], "additionalProperties": False}}}, ["rows"]))
add(sound("effect_volumes", "Noktus sound effect volumes",
    "sound/tbl/setbl.json: each sound effect's bank, program and volume (sound::EffectVolumes). docs/AUDIO_FRAMEWORK.md gives the table 3000 rows at most.",
    {"rows": {"type": "array", "maxItems": 3000, "items": {"type": "object", "properties": {"bank": num(0), "program": num(0), "volume": num(0)}, "additionalProperties": False}}}, ["rows"]))


# Where each kind's files sit, for VS Code's json.schemas (globs against the whole path).
G = "**/gameplay/"
FILE_MATCH = {
    **{kind: [f"{G}items/{kind}.json"] for kind in ("item_common", "items", "attachments", "weapons", "bait", "prices")},
    **{f"{kind}_patch": [f"{G}items/{kind}.patch.json"] for kind in ("item_common", "items", "attachments", "weapons", "bait", "prices")},
    "item": [f"{G}items/custom/*.json"],
    "weapon": [f"{G}items/weapons/*.json"],
    "attachment": [f"{G}items/attachments/*.json"],
    "weapon_buildup_patch": [f"{G}items/buildup.patch.json"],
    "dungeon_keys": [f"{G}items/dungeon_keys.json"],
    "dungeon_rules": [f"{G}dungeon/rules.json"],
    "combat_actions": [f"{G}combat/actions.json"],
    "combat_monsters": [f"{G}combat/monsters.json"],
    "dungeon_loot": [f"{G}dungeon/loot.json"],
    "dungeon_loot_patch": [f"{G}dungeon/loot.patch.json"],
    "enemy_floors": [f"{G}enemies/floors.json"],
    "enemy_floors_patch": [f"{G}enemies/floors.patch.json"],
    "qol_features": [f"{G}qol/features.json"],
    "fish": [f"{G}fishing/fish.json"],
    "fish_species": [f"{G}fishing/species/*.json"],
    "fishing_places": [f"{G}fishing/places.json"],
    "fish_prizes": [f"{G}fishing/prizes.json"],
    "quest": [f"{G}quests/*.json"],
    "ui_scene": [f"{G}ui/scenes/*.json"],
    "ui_theme": [f"{G}ui/themes/*.json"],
    "georama_parts": [f"{G}georama/parts.json"],
    "georama_atla": [f"{G}georama/atla.json"],
    "wind": [f"{G}visuals/wind.json"],
    "grass": [f"{G}visuals/grass.json"],
    "vegetation": [f"{G}visuals/vegetation.json"],
    "datapacks": ["**/datapacks/datapacks.json"],
    "copies": ["**/copies.json"],
    "modpack": ["**/modpack.json"],
    "mod_report": ["**/mod_report.json"],
    "lang": ["**/lang/*.json"],
    "lang_patches": ["**/lang/patches/*.json"],
    "config": ["**/save/config.json"],
    "soundtrack": ["**/soundtrack/soundtrack.json"],
    "sound_pack": ["**/*.sound.json"],
    "bank": ["**/*.sound/bank.json"],
    "sequence": ["**/*.sound/sequences/*.json"],
    "sequence_volumes": ["**/sound/tbl/sqtbl.json"],
    "effect_volumes": ["**/sound/tbl/setbl.json"],
}


def outputs():
    """Every file this writes, by path, with its text."""
    files = {}
    names = []
    for name, schema in SCHEMAS:
        files[HERE / "schema" / f"{name}.schema.json"] = json.dumps(schema, indent=2, ensure_ascii=False) + "\n"
        names.append(name)
    files[HERE / "vanilla.json"] = json.dumps(V, indent=1) + "\n"
    differ = set(names) ^ set(FILE_MATCH)
    assert not differ, f"FILE_MATCH and the schemas differ: {differ}"
    files[HERE / "vscode-settings.json"] = vscode_settings(lambda name: f"{BASE}{name}.schema.json")
    return files


def vscode_settings(url):
    settings = {"json.schemas": [{"fileMatch": matches, "url": url(name)} for name, matches in FILE_MATCH.items()]}
    return json.dumps(settings, indent=2) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--check", action="store_true", help="write nothing; fail when a file is not what this would write")
    parser.add_argument("--local", action="store_true", help="print VS Code settings pointing at schema/ on disk, and write nothing")
    args = parser.parse_args()
    if args.local:
        print(vscode_settings(lambda name: (HERE / "schema" / f"{name}.schema.json").as_uri()), end="")
        return 0
    files = outputs()
    stale = [path for path, text in files.items() if not path.exists() or path.read_text(encoding="utf-8") != text]
    extra = [path for path in (HERE / "schema").glob("*.schema.json") if path not in files] if (HERE / "schema").exists() else []
    if args.check:
        for path in stale + extra:
            print(f"build_schemas.py: {path.relative_to(HERE.parents[1]).as_posix()} is stale; run python tools/datapacks/build_schemas.py")
        return 1 if stale or extra else 0
    (HERE / "schema").mkdir(exist_ok=True)
    for path in stale:
        path.write_text(files[path], encoding="utf-8", newline="\n")
    for path in extra:
        path.unlink()
    print(f"{len(SCHEMAS)} schemas, {len(stale)} files written, {len(extra)} removed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
