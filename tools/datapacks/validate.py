"""Checks Noktus Nimbus datapack files against the schemas in schema/.

    python validate.py PATH...               each file, or every .json under each folder
    python validate.py --check-ids PATH...   also the checks across files the game makes
    python validate.py --self-test [PATH...] the shipped documents and tests/examples must pass, and each
                                             case in tests/cases.py must fail as expected; extra PATHs
                                             are checked as files that must pass too

A file's schema is picked by its "kind", or by its name for the files that have none:
datapacks.json, modpack.json, config.json, soundtrack.json, lang/<language>.json and
lang/patches/*.json. Prints "file: ok", or each error with its JSON path. Exits 1 on any error.
Warnings are printed but do not fail.
"""

import argparse
import difflib
import json
import re
import sys
from pathlib import Path

try:
    import jsonschema
    from jsonschema import Draft202012Validator
except ImportError:
    sys.exit("validate.py needs jsonschema: python -m pip install jsonschema")

HERE = Path(__file__).resolve().parent
PORT = HERE.parents[1] / "port"
# What the game ships that the self-test checks: the compiled tables' documents, the shipped packs and the languages.
SHIPPED = [PORT / "gameplay", PORT / "datapacks", PORT / "lang",
           # The mod API's version 1 packs (port/src/tests/packs_v1): the schemas must go on taking them, as the game must.
           PORT / "src/tests/packs_v1"]
SCHEMAS = HERE / "schema"
VANILLA = json.loads((HERE / "vanilla.json").read_text(encoding="utf-8"))
LANGUAGES = {"ja_jp", "en_us", "en_gb", "fr_fr", "de_de", "it_it", "es_es"}
BY_NAME = {"datapacks.json": "datapacks", "modpack.json": "modpack", "config.json": "config", "soundtrack.json": "soundtrack"}
COMMENTS_ALLOWED = {"config", "soundtrack"}  # config.cpp and soundtrack.cpp parse with comments on
TABLE_ROWS = {"item_common": "records", "items": "items", "attachments": "attachments", "weapons": "weapons", "bait": "bait", "prices": "prices"}
FIXED = {"item_common": ("kind", "index"), "weapons": ("owner", "hole_num")}
SKIP_NAMES = {"languages.json", "data_version.json", "release.json"}  # the converter's own notes, not read as documents


# ---- reading ----

class JsonError(Exception):
    pass


def strip_comments(text):
    """Drops // and /* */ comments outside strings, as nlohmann::json's ignore_comments does."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if c == '"':
            j = i + 1
            while j < n and text[j] != '"':
                j += 2 if text[j] == "\\" else 1
            out.append(text[i:j + 1])
            i = j + 1
        elif text.startswith("//", i):
            j = text.find("\n", i)
            i = n if j < 0 else j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            if j < 0:
                raise JsonError("a /* comment is not closed")
            out.append(" ")
            i = j + 2
        else:
            out.append(c)
            i += 1
    return "".join(out)


def load(path, comments):
    text = path.read_bytes().decode("utf-8-sig") if path.read_bytes()[:3] == b"\xef\xbb\xbf" else path.read_bytes().decode("utf-8")
    if comments:
        text = strip_comments(text)
    duplicates = []

    def pairs(items):
        seen = {}
        for key, value in items:
            if key in seen:
                duplicates.append(key)
            seen[key] = value
        return seen

    def constant(name):
        raise JsonError(f"{name} is not JSON")

    try:
        document = json.loads(text, object_pairs_hook=pairs, parse_constant=constant)
    except json.JSONDecodeError as error:
        raise JsonError(f"not JSON: {error.msg} at line {error.lineno} column {error.colno}") from None
    return document, duplicates


# ---- schemas ----

def is_integer(checker, instance):
    # nlohmann::json keeps 1.0 a float and the readers' is_number_integer() refuses it.
    return isinstance(instance, int) and not isinstance(instance, bool)


Validator = jsonschema.validators.extend(Draft202012Validator, type_checker=Draft202012Validator.TYPE_CHECKER.redefine("integer", is_integer))
_validators = {}


def validator(kind):
    if kind not in _validators:
        path = SCHEMAS / f"{kind}.schema.json"
        _validators[kind] = Validator(json.loads(path.read_text(encoding="utf-8"))) if path.exists() else None
    return _validators[kind]


def pick(path, document):
    """The schema a file takes, or None with the reason."""
    if path.name in BY_NAME:
        return BY_NAME[path.name], None
    parent = path.parent.name.lower()
    if parent == "patches" and path.parent.parent.name.lower() == "lang":
        return "lang_patches", None
    if isinstance(document, dict) and isinstance(document.get("kind"), str):
        kind = document["kind"]
        return (kind, None) if validator(kind) else (None, f"no schema for kind {kind!r}")
    if parent == "lang" or path.stem.lower() in LANGUAGES:
        return "lang", None
    return None, "no \"kind\", and the file name is not one the game reads without one"


def kind_for(path):
    """The schema by name alone, for reading with comments before the kind is known."""
    return BY_NAME.get(path.name)


def json_path(parts):
    out = "$"
    for part in parts:
        out += f"[{part}]" if isinstance(part, int) else (f".{part}" if re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", str(part)) else f"[{json.dumps(part)}]")
    return out


JSON_TYPES = {"object": dict, "array": list, "string": str, "boolean": bool, "null": type(None)}


def wrong_type(error):
    """Whether an anyOf branch failed only because the value is of another type than the branch wants."""
    if error.validator == "type" and not error.relative_path:
        return True
    if error.validator in ("enum", "const") and not error.relative_path:
        values = error.validator_value if error.validator == "enum" else [error.validator_value]
        return not any(type(v) is type(error.instance) or (isinstance(v, (int, float)) and isinstance(error.instance, (int, float)) and not isinstance(v, bool) and not isinstance(error.instance, bool)) for v in values)
    return False


def resolve(error):
    """The error worth reporting: inside an anyOf or oneOf, the branch the value was meant for."""
    if error.validator in ("anyOf", "oneOf") and error.context:
        branches = {}
        for sub in error.context:
            branches.setdefault(sub.relative_schema_path[0], []).append(sub)
        meant = [subs for subs in branches.values() if not any(wrong_type(sub) for sub in subs)]
        if len(meant) == 1:
            return resolve(jsonschema.exceptions.best_match(meant[0]))
    return error


def only_one_of(error):
    """Branches that each only require one key: \"give one of these\"."""
    branches = error.validator_value
    if error.validator in ("oneOf", "anyOf") and all(isinstance(b, dict) and list(b) == ["required"] and len(b["required"]) == 1 for b in branches):
        return [b["required"][0] for b in branches]
    return None


def describe(error):
    """One line for a schema error, with the schema's errorMessage where it has one."""
    if isinstance(error.schema, dict) and "errorMessage" in error.schema:
        return error.schema["errorMessage"]
    keys = only_one_of(error)
    if keys:
        given = [k for k in keys if isinstance(error.instance, dict) and k in error.instance]
        return f"gives {' and '.join(given)}; give only one of {', '.join(keys)}" if given else f"needs one of {', '.join(keys)}"
    if error.validator in ("anyOf", "oneOf"):
        wanted = []
        for branch in error.validator_value:
            if isinstance(branch, dict):
                if "enum" in branch:
                    wanted.append(f"one of {branch['enum']}")
                elif "$ref" in branch:
                    wanted.append("an ID")
                elif branch.get("type") and "pattern" not in branch:
                    wanted.append(branch["type"])
        wanted = [w for w in wanted if w]
        return f"{json.dumps(error.instance)[:80]} is not valid here" + (f"; it should be {' or '.join(map(str, wanted))}" if wanted else "")
    if error.validator == "enum" and len(error.validator_value) > 12:
        close = difflib.get_close_matches(str(error.instance), [str(v) for v in error.validator_value], n=1)
        hint = f"; did you mean {close[0]}?" if close else ""
        return f"{json.dumps(error.instance)} is not one of the {len(error.validator_value)} values allowed here{hint}"
    if error.validator == "additionalProperties" and isinstance(error.instance, dict):
        allowed = list(error.schema.get("properties", {}))
        extra = [k for k in error.instance if k not in allowed and not any(re.search(p, k) for p in error.schema.get("patternProperties", {}))]
        notes = []
        for key in extra:
            close = difflib.get_close_matches(key, allowed, n=1)
            notes.append(f"{key!r} is not a field here" + (f" (did you mean {close[0]!r}?)" if close else ""))
        if notes:
            return "; ".join(notes)
    if error.validator in ("minItems", "maxItems") and isinstance(error.instance, list):
        count, limit = len(error.instance), error.validator_value
        if error.validator == "minItems":
            return "is empty, and needs an entry at least" if count == 0 else f"has {count} entries, and needs {limit} at least (is too short)"
        return f"has {count} entries, and takes {limit} at most (is too long)"
    if error.validator == "pattern" and isinstance(error.schema, dict) and error.schema.get("description"):
        return f"{json.dumps(error.instance)} does not match the form: {error.schema['description']}"
    if error.validator == "pattern" and isinstance(error.schema, dict) and error.schema.get("patternErrorMessage"):
        return f"{json.dumps(error.instance)} does not match: {error.schema['patternErrorMessage']}"
    if error.validator == "required":
        return error.message.replace("is a required property", "is required")
    if error.validator is None or error.validator is False or error.message.startswith("False schema"):
        return "is not allowed here"
    message = error.message
    return message if len(message) < 300 else message[:280] + "..."


def schema_errors(kind, document):
    out = []
    for error in sorted(validator(kind).iter_errors(document), key=lambda e: list(map(str, e.absolute_path))):
        error = resolve(error)
        message = describe(error)
        if "propertyNames" in error.absolute_schema_path:
            message = f"key {json.dumps(error.instance)}: {message}"
        out.append((json_path(list(error.absolute_path)), message))
    seen, unique = set(), []
    for entry in out:
        if entry not in seen:
            seen.add(entry)
            unique.append(entry)
    return unique


# ---- checks within one file ----

def fold(name):
    return name.casefold()


def file_named_for(path, document, errors, what):
    ident = document.get("id")
    if isinstance(ident, str) and fold(path.stem) != fold(ident.replace(":", ".")):
        errors.append(("$.id", f"a {what} file must be named for its ID: {ident.replace(':', '.')}.json, not {path.name}"))


def place(value, ids):
    """A dungeon's or town's number by its ID, bare name or number (world::Dungeon, world::Town), or None."""
    if isinstance(value, bool):
        return None
    if isinstance(value, int):
        return value if 0 <= value < len(ids) else None
    if isinstance(value, str):
        for index, ident in enumerate(ids):
            if value in (ident, ident.removeprefix("vanilla:")):
                return index
    return None


def dungeon_number(value):
    return place(value, VANILLA["dungeons"])


def town_number(value):
    return place(value, VANILLA["towns"])


ITEM_NUMBERS = {ident: int(number) for number, ident in VANILLA["items"].items()}


def row_item(row):
    """An item table row's item number, by its id or item_no (item::RowsByItem), or None."""
    if isinstance(row.get("id"), str) and row["id"] in ITEM_NUMBERS:
        return ITEM_NUMBERS[row["id"]]
    return row.get("item_no") if isinstance(row.get("item_no"), int) else None


def duplicates(rows, key, where, errors, what, normalize=None):
    seen = {}
    for index, row in enumerate(rows):
        if isinstance(row, dict) and key in row:
            value = json.dumps(normalize(row[key]) if normalize else row[key], sort_keys=True)
            if value in seen:
                errors.append((f"{where}[{index}].{key}", f"{what} {row[key]} is listed twice (first at [{seen[value]}])"))
            else:
                seen[value] = index


def check_span(value, where, errors):
    if isinstance(value, list) and len(value) == 2 and all(isinstance(v, int) for v in value) and value[1] < value[0]:
        errors.append((where, f"the most ({value[1]}) is below the fewest ({value[0]})"))


def check_sizes(row, where, errors):
    low, high = row.get("min_size"), row.get("max_size")
    if isinstance(low, (int, float)) and isinstance(high, (int, float)) and not high > low:
        errors.append((f"{where}.max_size", f"max_size ({high}) must be above min_size ({low})"))
    baits = row.get("food_affinity")
    if isinstance(baits, list):
        duplicates(baits, "bait", f"{where}.food_affinity", errors, "bait")


def walk_quest(document):
    """Every stage, text, item and species the quest names, with where."""
    stages, texts, items, species, baits, places = [], [], [], [], [], []

    def condition(value, where):
        if not isinstance(value, dict) or len(value) != 1:
            return
        (name, inner), = value.items()
        here = f"{where}.{name}"
        if name == "at_stage":
            stages.append((inner, here))
        elif name == "at_stages" and isinstance(inner, list):
            stages.extend((s, f"{here}[{i}]") for i, s in enumerate(inner))
        elif name == "has_item":
            items.append((inner.get("item") if isinstance(inner, dict) else inner, here))
        elif name in ("all", "any") and isinstance(inner, list):
            for i, c in enumerate(inner):
                condition(c, f"{here}[{i}]")
        elif name == "not":
            condition(inner, here)

    def arguments(value, where):
        for i, arg in enumerate(value if isinstance(value, list) else []):
            if isinstance(arg, dict):
                for key in ("item_name", "item_count"):
                    if key in arg and not any(k in arg for k in ("var", "var_left", "system_text")):
                        items.append((arg[key], f"{where}.args[{i}].{key}"))

    def steps(value, where):
        for i, step in enumerate(value if isinstance(value, list) else []):
            here = f"{where}[{i}]"
            if not isinstance(step, dict):
                continue
            verb = next((v for v in ("say_then_close", "say", "ask", "stage", "set_var", "add_var", "give_item", "take_item", "show_item_received", "give_money", "take_money", "if", "open_shop") if v in step), None)
            if verb in ("say", "say_then_close", "ask"):
                texts.append((step[verb], f"{here}.{verb}"))
                arguments(step.get("args"), here)
                for c, choice in enumerate(step.get("choices", []) if verb == "ask" and isinstance(step.get("choices"), list) else []):
                    if isinstance(choice, dict):
                        texts.append((choice.get("label"), f"{here}.choices[{c}].label"))
                        steps(choice.get("steps"), f"{here}.choices[{c}].steps")
            elif verb == "stage":
                stages.append((step["stage"], f"{here}.stage"))
            elif verb in ("give_item", "take_item", "show_item_received"):
                items.append((step[verb], f"{here}.{verb}"))
            elif verb == "if":
                condition(step["if"], f"{here}.if")
            elif verb == "open_shop" and isinstance(step["open_shop"], dict):
                shop = step["open_shop"]
                for g, good in enumerate(shop.get("goods", []) if isinstance(shop.get("goods"), list) else []):
                    if isinstance(good, dict):
                        items.append((good.get("item"), f"{here}.open_shop.goods[{g}].item"))
                for moment, text in (shop.get("lines") or {}).items() if isinstance(shop.get("lines"), dict) else []:
                    texts.append((text, f"{here}.open_shop.lines.{moment}"))
            if verb in ("give_item", "take_item", "show_item_received", "take_money", "if"):
                steps(step.get("then"), f"{here}.then")
                steps(step.get("else"), f"{here}.else")

    for i, rule in enumerate(document.get("rules", []) if isinstance(document.get("rules"), list) else []):
        if isinstance(rule, dict):
            stages.append((rule.get("from"), f"$.rules[{i}].from"))
            stages.append((rule.get("to"), f"$.rules[{i}].to"))
            condition(rule.get("when"), f"$.rules[{i}].when")
    for i, option in enumerate(document.get("options", []) if isinstance(document.get("options"), list) else []):
        if isinstance(option, dict):
            texts.append((option.get("label"), f"$.options[{i}].label"))
            condition(option.get("when"), f"$.options[{i}].when")
            steps(option.get("steps"), f"$.options[{i}].steps")
    for i, counter in enumerate(document.get("counters", []) if isinstance(document.get("counters"), list) else []):
        if isinstance(counter, dict):
            for s, stage in enumerate(counter.get("while_at", []) if isinstance(counter.get("while_at"), list) else []):
                stages.append((stage, f"$.counters[{i}].while_at[{s}]"))
            named = counter.get("species")
            for s, one in enumerate(named if isinstance(named, list) else [named] if named is not None else []):
                species.append((one, f"$.counters[{i}].species" + (f"[{s}]" if isinstance(named, list) else "")))
            if "bait" in counter:
                baits.append((counter["bait"], f"$.counters[{i}].bait"))
            if "place" in counter:
                places.append((counter["place"], f"$.counters[{i}].place"))
    return stages, texts, items, species, baits, places


def check_weapon_row(row, where, errors):
    """What item::CheckWeapons sets back as compiled, and reports."""
    number = str(row_item(row))
    holes = VANILLA["weapon_holes"].get(number)
    if holes and isinstance(row.get("hole"), list) and len(row["hole"]) == len(holes):
        if [1 if hole else 0 for hole in row["hole"]] != holes:
            errors.append((f"{where}.hole", "a hole may change its kind, not be moved or added: the game sets the row's holes back (item::CheckWeapons)"))


OPPOSED = [("money_up", "money_down"), ("quench", "thirst"), ("fragile", "durable"), ("drain", "heal")]  # CheckWeaponOptionStatus


def check_abilities(value, where, errors):
    if isinstance(value, list):
        for pair in OPPOSED:
            if all(name in value for name in pair):
                errors.append((where, f"{pair[0]} and {pair[1]} cancel each other: the game refuses the document (item::ParseAbilities)"))


def check_links(links, where, errors, key=("from", "into")):
    """A link stated twice refuses the patch, or leaves out a custom weapon's links (item::ParsePatch)."""
    seen = {}
    for index, entry in enumerate(links if isinstance(links, list) else []):
        if isinstance(entry, dict) and all(isinstance(entry.get(k), str) for k in key):
            pair = tuple(entry[k] for k in key)
            if pair in seen:
                errors.append((f"{where}[{index}]", f"{' into '.join(pair)} is listed twice (first at [{seen[pair]}]); the game refuses the {'patch' if key == ('from', 'into') else 'links'}"))
            else:
                seen[pair] = index


def check_custom_weapon(document, errors):
    check_abilities(document.get("abilities"), "$.abilities", errors)
    base = VANILLA["weapons"].get(document.get("base"))
    unique = (document.get("traits") or {}).get("unique") if isinstance(document.get("traits"), dict) else None
    instead = VANILLA["weapons"].get(unique.get("instead")) if isinstance(unique, dict) else None
    if base and instead and instead["owner"] != base["owner"]:
        errors.append(("$.traits.unique.instead", f"{unique['instead']} is another character's weapon; it must be one of {document['base']}'s character's (item::ParseTraits)"))
    for key in ("builds_from", "builds_into"):
        check_links(document.get(key), f"$.{key}", errors, key=("weapon",))


def check_custom_attachment(document, errors):
    check_abilities(document.get("abilities"), "$.abilities", errors)
    rolled = document.get("roll") if "roll" in document else VANILLA["stat_attachments"].get(document.get("base"))
    if isinstance(rolled, int):
        rolled = ["attack", "endurance", "speed", "magic"][rolled]
    stats = document.get("stats")
    if isinstance(rolled, str) and isinstance(stats, dict) and stats.get(rolled, 0) != 0:
        errors.append((f"$.stats.{rolled}", f"it rolls into {rolled}, which can't have a stated value too (item::ParseCustomAttachment)"))


def check_enemy_floors(kind, document, errors):
    rows = document.get("dungeons")
    if not isinstance(rows, list):
        return
    duplicates(rows, "dungeon", "$.dungeons", errors, "dungeon", dungeon_number)
    counts = VANILLA["enemy_floors"]
    for index, row in enumerate(rows):
        number = dungeon_number(row.get("dungeon")) if isinstance(row, dict) else None
        if number is None or number >= len(counts):
            continue
        count = counts[number]
        for side in ("floors", "back_floors"):
            value = row.get(side)
            if kind == "enemy_floors" and isinstance(value, list) and len(value) != count:
                errors.append((f"$.dungeons[{index}].{side}", f"dungeon {row['dungeon']} must list each of its {count} floors, not {len(value)} (Reader::Side)"))
            if kind == "enemy_floors_patch" and isinstance(value, dict):
                for key in value:
                    if key.isdigit() and not 1 <= int(key) <= count:
                        errors.append((f"$.dungeons[{index}].{side}.{key}", f"floor {key} is not one from 1 to {count} (Reader::PatchSide); the whole patch is left out"))


def list_entries(change, where):
    """The entries of a list a patch gives, as a list or an edit ({"add", "remove"}), each with where it is."""
    if isinstance(change, list):
        return [(f"{where}[{i}]", value) for i, value in enumerate(change)]
    if isinstance(change, dict):
        return [(f"{where}.{key}[{i}]", value) for key in ("add", "remove") for i, value in enumerate(change.get(key) or []) if isinstance(change.get(key), list)]
    return []


def is_shipped(path):
    """Whether a file is one of the game's own documents, or the copy of one a build or a setup makes."""
    shipped = PORT / "gameplay/ui/scenes" / Path(path).name
    return shipped.is_file() and shipped.read_bytes() == Path(path).read_bytes()


def check_document(path, kind, document):
    """The checks one file allows that a schema cannot make. Returns errors."""
    errors = []
    if not isinstance(document, dict):
        return errors
    if kind == "ui_scene" and str(document.get("id", "")).startswith("game:") and not is_shipped(path):
        errors.append(("$.id", "is one of the game's own screens (game:...), which packs can't change yet (native_config::ReadOwn refuses it)"))
    if kind in TABLE_ROWS or kind.removesuffix("_patch") in TABLE_ROWS:
        table = kind.removesuffix("_patch")
        rows = document.get(TABLE_ROWS[table])
        if isinstance(rows, list):
            seen = {}
            for index, row in enumerate(rows):
                if not isinstance(row, dict):
                    continue
                number = row_item(row)
                where = f"$.{TABLE_ROWS[table]}[{index}]"
                if isinstance(row.get("id"), str) and isinstance(row.get("item_no"), int) and number != row["item_no"]:
                    errors.append((f"{where}.item_no", f"{row['id']} is item {number}, not {row['item_no']} (item::RowsByItem refuses the document)"))
                if number is not None:
                    if number in seen:
                        errors.append((where, f"item {number} is listed twice (first at [{seen[number]}])"))
                    else:
                        seen[number] = index
                compiled = VANILLA["fixed"].get(table, {}).get(str(number))
                for name in FIXED.get(table, ()):
                    if compiled and name in row and row[name] != compiled[name]:
                        errors.append((f"{where}.{name}", f"{name} cannot change: item {number} keeps {compiled[name]} (item::PutFields)"))
                if table == "weapons":
                    check_weapon_row(row, where, errors)
    elif kind == "item":
        file_named_for(path, document, errors, "custom item")
    elif kind == "weapon":
        file_named_for(path, document, errors, "custom weapon")
        check_custom_weapon(document, errors)
    elif kind == "attachment":
        file_named_for(path, document, errors, "custom attachment")
        check_custom_attachment(document, errors)
    elif kind == "weapon_buildup_patch":
        check_links(document.get("links"), "$.links", errors)
    elif kind == "dungeon_keys":
        rows = document.get("dungeons")
        if isinstance(rows, list):
            duplicates(rows, "dungeon", "$.dungeons", errors, "dungeon", dungeon_number)
            seen = {}
            for index, row in enumerate(rows):
                for field in ("locked_door", "floor_exit", "back_floor"):
                    for i, item in enumerate(row.get(field, []) if isinstance(row, dict) and isinstance(row.get(field), list) else []):
                        where = f"$.dungeons[{index}].{field}[{i}]"
                        if item in seen:
                            errors.append((where, f"{item} is already at {seen[item]}; an item is one dungeon's key at most (item::LoadDungeonKeys)"))
                        else:
                            seen[item] = where
    elif kind in ("dungeon_loot", "dungeon_loot_patch"):
        rows = document.get("dungeons")
        if isinstance(rows, list):
            duplicates(rows, "dungeon", "$.dungeons", errors, "dungeon", dungeon_number)
            for index, row in enumerate(rows):
                for field in ("chests", "back_floor_chests"):
                    if isinstance(row, dict) and isinstance(row.get(field), list):
                        duplicates(row[field], "floor", f"$.dungeons[{index}].{field}", errors, "floor")
    elif kind == "fish":
        rows = document.get("fish")
        if isinstance(rows, list):
            duplicates(rows, "fish_kind", "$.fish", errors, "fish_kind")
            for index, row in enumerate(rows):
                if isinstance(row, dict):
                    if isinstance(row.get("fish_kind"), int) and "id" in row and row["id"] != f"vanilla:fish_{row['fish_kind']}":
                        errors.append((f"$.fish[{index}].id", f"fish_kind {row['fish_kind']} must be vanilla:fish_{row['fish_kind']}, not {row['id']}"))
                    check_sizes(row, f"$.fish[{index}]", errors)
    elif kind == "fish_species":
        file_named_for(path, document, errors, "species")
        check_sizes(document, "$", errors)
    elif kind == "fishing_places":
        rows = document.get("places")
        if isinstance(rows, list):
            duplicates(rows, "spot", "$.places", errors, "spot")
            for index, row in enumerate(rows):
                if not isinstance(row, dict):
                    continue
                for stage in ("bite", "fight"):
                    settings = row.get(stage)
                    if isinstance(settings, dict):
                        for key in ("hook_ticks", "wait", "window"):
                            check_span(settings.get(key), f"$.places[{index}].{stage}.{key}", errors)
                        for key, value in (settings.get("nibble") or {}).items() if isinstance(settings.get("nibble"), dict) else []:
                            check_span(value, f"$.places[{index}].{stage}.nibble.{key}", errors)
                spawn = row.get("spawn")
                if isinstance(spawn, dict):
                    duplicates(spawn.get("fish", []) if isinstance(spawn.get("fish"), list) else [], "fish", f"$.places[{index}].spawn.fish", errors, "fish")
    elif kind == "quest":
        ident = document.get("id")
        if isinstance(ident, str) and fold(path.stem) != fold(ident.replace(":", ".")):
            errors.append(("$.id", f"a quest file must be named for its ID: {ident.replace(':', '.')}.json, not {path.name}"))
        stages, texts, _, _, _, _ = walk_quest(document)
        known_stages = document.get("stages") if isinstance(document.get("stages"), list) else []
        known_texts = document.get("text") if isinstance(document.get("text"), dict) else {}
        for stage, where in stages:
            if isinstance(stage, str) and stage not in known_stages:
                errors.append((where, f"{stage} is not one of the quest's stages (Parser::Stage)"))
        for text, where in texts:
            if isinstance(text, str) and text not in known_texts:
                errors.append((where, f"no text called {text} (Parser::TextAt)"))
    elif kind == "georama_parts":
        rows = document.get("towns")
        if isinstance(rows, list):
            duplicates(rows, "town", "$.towns", errors, "town", town_number)
            for index, row in enumerate(rows):
                if isinstance(row, dict):
                    duplicates(row.get("parts", []) if isinstance(row.get("parts"), list) else [], "part", f"$.towns[{index}].parts", errors, "part")
                    duplicates(row.get("elements", []) if isinstance(row.get("elements"), list) else [], "element", f"$.towns[{index}].elements", errors, "element")
    elif kind in ("enemy_floors", "enemy_floors_patch"):
        check_enemy_floors(kind, document, errors)
    elif kind == "georama_atla":
        rows = document.get("dungeons")
        if isinstance(rows, list):
            duplicates(rows, "dungeon", "$.dungeons", errors, "dungeon", dungeon_number)
    elif kind == "bank":
        for index, vag in enumerate(document.get("vags", []) if isinstance(document.get("vags"), list) else []):
            if isinstance(vag, dict) and isinstance(vag.get("loop_start"), int) and isinstance(vag.get("loop_end"), int) and vag["loop_start"] >= vag["loop_end"]:
                errors.append((f"$.vags[{index}].loop_start", f"loop_start ({vag['loop_start']}) must be below loop_end ({vag['loop_end']})"))
    elif kind == "datapacks":
        order = document.get("load_order")
        if isinstance(order, list):
            seen = set()
            for index, name in enumerate(order):
                if isinstance(name, str) and fold(name) in seen:
                    errors.append((f"$.load_order[{index}]", f"{name} is listed twice"))
                seen.add(fold(name) if isinstance(name, str) else name)
    return errors


# ---- checks across files (--check-ids) ----

class World:
    """What the files given define between them, on top of retail's."""

    def __init__(self):
        self.items = set(VANILLA["items"].values())
        self.baits = set(VANILLA["baits"])
        self.species = set(VANILLA["species"])
        self.places = set(VANILLA["places"])
        self.quests = {}
        self.langs = {}  # language -> every key the files given hold for it, merged as the game merges them
        # Every weapon by ID: its character, and its place in the character's run (None for a custom weapon, never broken or starting).
        self.weapons = {weapon: {"owner": info["owner"], "place": info["place"]} for weapon, info in VANILLA["weapons"].items()}
        self.customs = {}  # custom ID -> the kind item::LoadCustom keeps it as: items first, then weapons, then attachments

    def add(self, path, kind, document):
        if not isinstance(document, dict):
            return
        if kind in ("item", "weapon", "attachment") and isinstance(document.get("id"), str):
            order = ("item", "weapon", "attachment")
            kept = self.customs.get(document["id"])
            if kept is None or order.index(kind) < order.index(kept):
                self.customs[document["id"]] = kind
            self.items.add(document["id"])
            if kind == "item" and isinstance(document.get("bait"), dict):
                self.baits.add(document["id"])
            if kind == "weapon" and document.get("base") in VANILLA["weapons"]:
                self.weapons.setdefault(document["id"], {"owner": VANILLA["weapons"][document["base"]]["owner"], "place": None})
        elif kind == "fish_species" and isinstance(document.get("id"), str):
            self.species.add(document["id"])
        elif kind == "quest" and isinstance(document.get("id"), str):
            self.quests[document["id"]] = document
        elif kind == "lang":
            self.langs.setdefault(path.stem.lower(), set()).update(document)


def cross_checks(path, kind, document, world):
    errors, warnings = [], []
    if not isinstance(document, dict):
        return errors, warnings

    def item(value, where, what="item"):
        if isinstance(value, str) and value not in world.items:
            errors.append((where, f"no {what} is called {value}" + hint(value, world.items)))

    def bait(value, where):
        if isinstance(value, str):
            if value not in world.items:
                errors.append((where, f"no item is called {value}" + hint(value, world.items)))
            elif value not in world.baits:
                errors.append((where, f"{value} is not a bait (it has no Bait trait)"))

    def species(value, where, warn=False):
        if isinstance(value, str) and value not in world.species:
            (warnings if warn else errors).append((where, f"no species is called {value}" + hint(value, world.species)))

    def weapon_link(source, target, where):
        """Why the game would leave a build-up link out (item::WeaponNamed, Unfit), as an error."""
        for value in (source, target):
            if isinstance(value, str) and value not in world.weapons:
                errors.append((where, f"no weapon is called {value}" + hint(value, world.weapons) + "; the game leaves the link out"))
                return
        if not (isinstance(source, str) and isinstance(target, str)):
            return
        one, other = world.weapons[source], world.weapons[target]
        reason = None
        if one["owner"] != other["owner"]:
            reason = f"{target} is another character's weapon"
        elif source == target:
            reason = "a weapon can't build up into itself"
        elif one["place"] is not None and one["place"] < 1:
            reason = f"{source} is a broken weapon"
        elif other["place"] is not None and other["place"] < 2:
            reason = f"{target} is a broken or starting weapon"
        if reason:
            errors.append((where, f"{source} into {target} is left out: {reason} (item::LoadBuildUp)"))

    def pack_file(value, where, what):
        """A path the packs must hold: warned when this file's own pack doesn't, as another active pack may."""
        root = next((parent.parent for parent in path.parents if parent.name.lower() == "gameplay"), None)
        if isinstance(value, str) and root is not None and not (root / value).is_file():
            warnings.append((where, f"no {what} {value} in this pack ({root}); the game refuses the document unless another active pack holds it"))

    if kind in ("item", "weapon", "attachment"):
        ident = document.get("id")
        if isinstance(ident, str) and world.customs.get(ident, kind) != kind:
            errors.append(("$.id", f"{ident} is a custom {world.customs[ident]} too; the game leaves this {kind} out (item::LoadCustom)"))
        icon = document.get("icon")
        if isinstance(icon, str):
            pack_file(icon, "$.icon", "picture")
        model = document.get("model")
        if kind != "item":
            for place, value in ([("", model)] if isinstance(model, str) else model.items() if isinstance(model, dict) else []):
                pack_file(value, "$.model" + (f".{place}" if place else ""), "model")
    if kind == "weapon" and isinstance(document.get("id"), str):
        for key, outgoing in (("builds_into", True), ("builds_from", False)):
            for index, entry in enumerate(document.get(key) if isinstance(document.get(key), list) else []):
                if isinstance(entry, dict) and isinstance(entry.get("weapon"), str):
                    pair = (document["id"], entry["weapon"]) if outgoing else (entry["weapon"], document["id"])
                    weapon_link(*pair, f"$.{key}[{index}]")
    elif kind == "weapon_buildup_patch":
        for index, entry in enumerate(document.get("links") if isinstance(document.get("links"), list) else []):
            if isinstance(entry, dict):
                weapon_link(entry.get("from"), entry.get("into"), f"$.links[{index}]")
    elif kind == "dungeon_keys":
        for index, row in enumerate(document.get("dungeons", []) if isinstance(document.get("dungeons"), list) else []):
            for field in ("locked_door", "floor_exit", "back_floor"):
                for i, value in enumerate(row.get(field, []) if isinstance(row, dict) and isinstance(row.get(field), list) else []):
                    item(value, f"$.dungeons[{index}].{field}[{i}]")
    elif kind in ("dungeon_loot", "dungeon_loot_patch"):
        for index, row in enumerate(document.get("dungeons", []) if isinstance(document.get("dungeons"), list) else []):
            if not isinstance(row, dict):
                continue
            for value in (row.get("turned_down") or {}) if isinstance(row.get("turned_down"), dict) else []:
                item(value, f"$.dungeons[{index}].turned_down[{json.dumps(value)}]")
            for field in ("chests", "back_floor_chests"):
                chests = row.get(field)
                for c, chest in enumerate(chests if isinstance(chests, list) else []):
                    for i, value in enumerate(chest.get("items", []) if isinstance(chest, dict) and isinstance(chest.get("items"), list) else []):
                        item(value, f"$.dungeons[{index}].{field}[{c}].items[{i}]")
                # A patch's lists by floor, each a list or an edit (Reader::PatchChests).
                for key, change in (chests.items() if isinstance(chests, dict) else []):
                    for at, value in list_entries(change, f"$.dungeons[{index}].{field}.{key}"):
                        item(value, at)
            for field in ("clown", "back_floor_clown"):
                clown = row.get(field)
                for half in ("lower", "upper"):
                    offers = clown.get(half) if isinstance(clown, dict) else None
                    for o, offer in enumerate(offers if isinstance(offers, list) else []):
                        for at, value in list_entries(offer, f"$.dungeons[{index}].{field}.{half}[{o}]"):
                            item(value, at)
    elif kind in ("fish", "fish_species"):
        rows = document.get("fish") if kind == "fish" else [document]
        for index, row in enumerate(rows if isinstance(rows, list) else []):
            where = f"$.fish[{index}]" if kind == "fish" else "$"
            if isinstance(row, dict):
                for a, entry in enumerate(row.get("food_affinity", []) if isinstance(row.get("food_affinity"), list) else []):
                    if isinstance(entry, dict):
                        bait(entry.get("bait"), f"{where}.food_affinity[{a}].bait")
                item(row.get("item"), f"{where}.item")
    elif kind == "fishing_places":
        for index, row in enumerate(document.get("places", []) if isinstance(document.get("places"), list) else []):
            spawn = row.get("spawn") if isinstance(row, dict) else None
            if isinstance(spawn, dict):
                tables = [("fish", spawn.get("fish"))]
                if isinstance(spawn.get("rare"), dict):
                    tables.append(("rare.fish", spawn["rare"].get("fish")))
                for name, weights in tables:
                    for w, entry in enumerate(weights if isinstance(weights, list) else []):
                        if isinstance(entry, dict):
                            species(entry.get("fish"), f"$.places[{index}].spawn.{name}[{w}].fish")
    elif kind == "fish_prizes":
        for index, row in enumerate(document.get("prizes", []) if isinstance(document.get("prizes"), list) else []):
            if isinstance(row, dict):
                item(row.get("item"), f"$.prizes[{index}].item")
    elif kind == "quest":
        _, texts, items, named_species, baits, places = walk_quest(document)
        for value, where in items:
            item(value, where)
        for value, where in named_species:
            species(value, where, warn=True)
        for value, where in baits:
            if isinstance(value, str) and value not in world.baits:
                warnings.append((where, f"{value} is not a bait the files given define, so the counter never counts"))
        for value, where in places:
            if isinstance(value, str) and value not in world.places:
                warnings.append((where, f"{value} is not a fishing place ({', '.join(sorted(world.places))})"))
        ident = document.get("id")
        if world.langs and isinstance(ident, str) and isinstance(document.get("text"), dict):
            for language, keys in sorted(world.langs.items()):
                missing = [k for k in document["text"] if f"quest.{ident}.{k}" not in keys]
                if missing and language not in ("en_us", "en_gb"):
                    warnings.append(("$.text", f"the {language} files given have no translation of {', '.join(missing)}"))
    elif kind == "lang" and world.quests:
        for key in document:
            parts = key.split(".", 2)
            if len(parts) == 3 and parts[0] == "quest" and parts[1] in world.quests:
                texts = world.quests[parts[1]].get("text")
                if isinstance(texts, dict) and parts[2] not in texts:
                    warnings.append((json_path([key]), f"quest {parts[1]} has no text called {parts[2]}; this key is never shown"))
    elif kind == "datapacks":
        for index, name in enumerate(document.get("load_order", []) if isinstance(document.get("load_order"), list) else []):
            if isinstance(name, str) and not (path.parent / name).is_dir():
                warnings.append((f"$.load_order[{index}]", f"no pack folder {name} beside this file; the game skips it"))
    return errors, warnings


def hint(value, known):
    close = difflib.get_close_matches(value, list(known), n=1, cutoff=0.8)
    return f" (did you mean {close[0]}?)" if close else ""


# ---- running ----

def gather(paths):
    files = []
    for path in paths:
        path = Path(path)
        if path.is_dir():
            files.extend(sorted(p for p in path.rglob("*.json") if p.name not in SKIP_NAMES and "hashes" not in p.parts))
        elif path.exists():
            files.append(path)
        else:
            files.append(path)  # reported as missing
    return files


def run(paths, check_ids, quiet=False, out=print):
    """Validates the files; returns (errors, lines)."""
    loaded = []
    lines, error_count = [], 0

    def say(text):
        lines.append(text)
        if not quiet:
            out(text)

    for path in gather(paths):
        if not path.exists():
            say(f"{path}: no such file")
            error_count += 1
            continue
        named = kind_for(path)
        try:
            document, dupes = load(path, named in COMMENTS_ALLOWED)
        except (JsonError, UnicodeDecodeError) as error:
            say(f"{path}: {error}")
            error_count += 1
            continue
        kind, reason = pick(path, document)
        if kind is None:
            say(f"{path}: {reason}")
            error_count += 1
            continue
        loaded.append((path, kind, document, dupes))

    world = World()
    for path, kind, document, _ in loaded:
        world.add(path, kind, document)

    for path, kind, document, dupes in loaded:
        errors = schema_errors(kind, document)
        errors += [("$", f"key {json.dumps(key)} is given twice; the game reads only the last") for key in dupes]
        errors += check_document(path, kind, document)
        warnings = []
        if check_ids:
            more, warnings = cross_checks(path, kind, document, world)
            errors += more
        for where, message in errors:
            say(f"{path}: {where}: {message}")
        for where, message in warnings:
            say(f"{path}: warning: {where}: {message}")
        if not errors:
            say(f"{path}: ok ({kind})")
        error_count += len(errors)
    return error_count, lines


def broken_case(case, folder):
    """Writes one case of tests/cases.py into folder: its source with the one mistake."""
    _, _, source, target, change, _ = case[:6]
    source_path = PORT / source.removeprefix("port:") if source.startswith("port:") else HERE / "tests" / source
    text = source_path.read_text(encoding="utf-8")
    if isinstance(change, tuple):
        _, old, new = change
        if old not in text:
            raise ValueError(f"{old!r} is not in {source}")
        text = text.replace(old, new, 1)
    elif change is not None:
        document = json.loads(strip_comments(text)) if source.endswith("config.json") else json.loads(text)
        change(document)
        text = json.dumps(document, indent=2, ensure_ascii=False) + "\n"
    out = folder / target
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(text, encoding="utf-8")


def self_test(extra):
    import tempfile
    sys.path.insert(0, str(HERE / "tests"))
    from cases import CASES

    examples = HERE / "tests" / "examples"
    failures = 0
    count, lines = run([*SHIPPED, examples, *map(Path, extra)], check_ids=True, quiet=True)
    checked = sum(1 for line in lines if ": ok (" in line)
    for line in lines:
        if ": ok (" not in line:
            print(f"{'FAIL' if ': warning: ' not in line else 'warn'} shipped or example: {line}")
    if count:
        failures += 1
    print(f"shipped and example files: {checked} ok, {count} errors")

    names = [case[0] for case in CASES]
    for name in sorted({n for n in names if names.count(n) > 1}):
        print(f"FAIL {name}: two cases have this name")
        failures += 1
    with tempfile.TemporaryDirectory() as temporary:
        for case in CASES:
            name, expected = case[0], case[5]
            check_ids = case[6] if len(case) > 6 else False
            folder = Path(temporary) / name
            try:
                broken_case(case, folder)
            except (OSError, ValueError, KeyError, IndexError, TypeError) as error:
                print(f"FAIL {name}: can't be made: {error}")
                failures += 1
                continue
            # Across files, a case is checked beside the examples, so the IDs they define are known.
            count, lines = run([folder, examples] if check_ids else [folder], check_ids=check_ids, quiet=True)
            text = "\n".join(lines)
            if count == 0:
                print(f"FAIL {name}: passed, but it should fail")
                failures += 1
            elif expected not in text:
                print(f"FAIL {name}: failed, but without {expected!r}:\n  " + "\n  ".join(lines))
                failures += 1
            else:
                print(f"ok   {name}: {next(line for line in lines if expected in line).split(': ', 1)[1]}")
    schemas = {p.name.removesuffix(".schema.json") for p in SCHEMAS.glob("*.schema.json")}
    covered = {case[1] for case in CASES}
    for name in sorted(schemas - covered):
        print(f"FAIL schema {name} has no broken test")
        failures += 1
    print("self-test " + ("passed" if not failures else f"failed ({failures})"))
    return 1 if failures else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("paths", nargs="*", help="files, or folders to search for .json files")
    parser.add_argument("--check-ids", action="store_true", help="also check the IDs files name against the items, baits and species the files given and retail define")
    parser.add_argument("--self-test", action="store_true", help="check the shipped documents and tests/examples (must pass) and tests/cases.py (each must fail)")
    parser.add_argument("--quiet", action="store_true", help="print only errors, warnings and the count")
    args = parser.parse_args()
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    if args.self_test:
        sys.exit(self_test(args.paths))
    if not args.paths:
        parser.error("give files or folders to check")
    printer = (lambda line: None if ": ok (" in line else print(line)) if args.quiet else print
    count, lines = run(args.paths, args.check_ids, out=printer)
    if args.quiet:
        print(f"{sum(1 for l in lines if ': ok (' in l)} ok, {count} errors")
    sys.exit(1 if count else 0)


if __name__ == "__main__":
    main()
