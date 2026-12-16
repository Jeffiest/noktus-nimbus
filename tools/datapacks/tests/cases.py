"""The self-test's broken cases: each a file of the game's or an example with one mistake.

validate.py --self-test writes each case into a temporary folder, as the file name given, and needs it to fail
with the expected text; every schema must have one. A source is a path under tests/examples, or under the
repository's port/ folder when it starts with "port:".
"""

import copy

GAME = "port:gameplay"
EF = "port:datapacks/enhanced_fishing"
EX = "examples"
BANK = f"{EX}/sound/sound/banks/example-0000000000000000.sound/bank.json"


def rows(key):
    return lambda d: d[key]


def setin(path, value):
    """Sets a value at a path of keys and indices; None deletes the key."""
    def change(d):
        node = d
        for part in path[:-1]:
            node = node[part]
        if value is None:
            del node[path[-1]]
        else:
            node[path[-1]] = value
    return change


def rename(path, new):
    def change(d):
        node = d
        for part in path[:-1]:
            node = node[part]
        node[new] = node.pop(path[-1])
    return change


def apply(*changes):
    def change(d):
        for c in changes:
            c(d)
    return change


def text_edit(old, new):
    return ("text", old, new)


# (case, schema, source, file name to write it as, change, expected text[, checked across files with the examples])
CASES = [
    # item tables
    ("item_common-typo", "item_common", f"{GAME}/items/item_common.json", "item_common.json", rename(["records", 0, "icon_index"], "icon_indx"), "'icon_indx' is not a field here (did you mean 'icon_index'?)"),
    ("item_common-range", "item_common", f"{GAME}/items/item_common.json", "item_common.json", setin(["records", 3, "icon_index"], 40000), "40000 is greater than the maximum of 32767"),
    ("item_common-missing", "item_common", f"{GAME}/items/item_common.json", "item_common.json", setin(["records", 5, "msg"], None), "'msg' is required"),
    ("item_common-model", "item_common", f"{GAME}/items/item_common.json", "item_common.json", setin(["records", 0, "model"], None), "'model' is required"),
    ("item_common-fixed", "item_common", f"{GAME}/items/item_common.json", "item_common.json", lambda d: d["records"][0].update(index=d["records"][0]["index"] + 1), "index cannot change"),
    ("item_common-twice", "item_common", f"{GAME}/items/item_common.json", "item_common.json", lambda d: d["records"][1].update(item_no=d["records"][0]["item_no"], id=d["records"][0]["id"]), "is listed twice"),
    ("item_common-id", "item_common", f"{GAME}/items/item_common.json", "item_common.json", lambda d: d["records"][1].update(id=d["records"][0]["id"]), "is item 81, not 82"),
    ("items-float", "items", f"{GAME}/items/items.json", "items.json", setin(["items", 0, "vol"], 1.0), "1.0 is not of type 'integer'"),
    ("items-row-missing", "items", f"{GAME}/items/items.json", "items.json", lambda d: d["items"].pop(), "is too short"),
    ("attachments-elem", "attachments", f"{GAME}/items/attachments.json", "attachments.json", lambda d: d["attachments"][0]["elem"].pop(), "is too short"),
    ("weapons-fixed", "weapons", f"{GAME}/items/weapons.json", "weapons.json", lambda d: d["weapons"][0].update(owner=(d["weapons"][0]["owner"] + 1) % 6), "owner cannot change"),
    ("weapons-range", "weapons", f"{GAME}/items/weapons.json", "weapons.json", setin(["weapons", 2, "buildup_mask0"], -1), "-1 is less than the minimum of 0"),
    ("bait-type", "bait", f"{GAME}/items/bait.json", "bait.json", setin(["bait", 0, "radius"], "far"), "'far' is not of type 'number'"),
    ("prices-range", "prices", f"{GAME}/items/prices.json", "prices.json", setin(["prices", 0, "buy_price"], 40000), "40000 is greater than the maximum of 32767"),
    ("item_common_patch-model", "item_common_patch", f"{EX}/gameplay/items/item_common.patch.json", "item_common.patch.json", setin(["records", 1, "model"], "w01"), "This item has no model to name"),
    ("items_patch-typo", "items_patch", "port:datapacks/qol/gameplay/items/items.patch.json", "items.patch.json", rename(["items", 0, "stack_kind"], "stak_kind"), "did you mean 'stack_kind'?"),
    ("items_patch-not-in-table", "items_patch", "port:datapacks/qol/gameplay/items/items.patch.json", "items.patch.json", setin(["items", 0, "item_no"], 81), "81 is not one of the 124 values allowed here"),
    ("items_patch-missing", "items_patch", "port:datapacks/qol/gameplay/items/items.patch.json", "items.patch.json", setin(["items", 0, "id"], None), "needs one of id, item_no"),
    ("items_patch-id", "items_patch", "port:datapacks/qol/gameplay/items/items.patch.json", "items.patch.json", setin(["items", 0, "id"], "vanilla:repair_powdr"), "is not one of"),
    ("attachments_patch-range", "attachments_patch", f"{EX}/gameplay/items/attachments.patch.json", "attachments.patch.json", setin(["attachments", 0, "elem", 4], 256), "256 is greater than the maximum of 255"),
    ("weapons_patch-fixed", "weapons_patch", f"{EX}/gameplay/items/weapons.patch.json", "weapons.patch.json", setin(["weapons", 0, "hole_num"], 6), "hole_num cannot change"),
    ("bait_patch-not-bait", "bait_patch", f"{EX}/gameplay/items/bait.patch.json", "bait.patch.json", setin(["bait", 0, "item_no"], 177), "177 is not one of the 13 values allowed here"),
    ("prices_patch-typo", "prices_patch", f"{EX}/gameplay/items/prices.patch.json", "prices.patch.json", rename(["prices", 0, "buy_price"], "buy"), "'buy' is not a field here"),
    # custom item
    ("item-file-name", "item", f"{EF}/gameplay/items/custom/chronicle.sea_rod.json", "chronicle.sea_rods.json", None, "must be named for its ID"),
    ("item-vanilla-id", "item", f"{EX}/gameplay/items/custom/chronicle.glow_worm.json", "vanilla.glow_worm.json", setin(["id"], "vanilla:glow_worm"), "does not match"),
    ("item-missing-text", "item", f"{EF}/gameplay/items/custom/chronicle.sea_rod.json", "chronicle.sea_rod.json", setin(["text"], None), "'text' is required"),
    ("item-rod-range", "item", f"{EF}/gameplay/items/custom/chronicle.sea_rod.json", "chronicle.sea_rod.json", lambda d: d.setdefault("rod", {}).update(heft=150), "150 is greater than the maximum of 100"),
    ("item-state", "item", f"{EX}/gameplay/items/custom/chronicle.glow_worm.json", "chronicle.glow_worm.json", setin(["state_version"], None), "'state_version' is a dependency of 'state'"),
    ("item-bait-typo", "item", f"{EX}/gameplay/items/custom/chronicle.glow_worm.json", "chronicle.glow_worm.json", rename(["bait", "radius"], "raduis"), "'radius' is required"),
    # dungeon
    ("dungeon_keys-twice", "dungeon_keys", f"{GAME}/items/dungeon_keys.json", "dungeon_keys.json", lambda d: d["dungeons"][1].setdefault("floor_exit", []).append(d["dungeons"][0]["locked_door"][0]), "an item is one dungeon's key at most"),
    ("dungeon_keys-range", "dungeon_keys", f"{GAME}/items/dungeon_keys.json", "dungeon_keys.json", setin(["dungeons", 0, "dungeon"], 7), "7 is greater than the maximum of 6"),
    ("dungeon_keys-unknown-item", "dungeon_keys", f"{GAME}/items/dungeon_keys.json", "dungeon_keys.json", setin(["dungeons", 0, "locked_door", 0], "vanilla:prickley"), "no item is called vanilla:prickley (did you mean vanilla:prickly?)", True),
    ("dungeon_rules-typo", "dungeon_rules", "port:datapacks/qol/gameplay/dungeon/rules.json", "rules.json", rename(["key_item_filter"], "key_item_filtr"), "did you mean 'key_item_filter'?"),
    ("dungeon_rules-kind", "dungeon_rules", "port:datapacks/qol/gameplay/dungeon/rules.json", "rules.json", setin(["schema_version"], 1), "2 was expected"),
    ("combat_actions-radius", "combat_actions", f"{GAME}/combat/actions.json", "actions.json", setin(["characters", "toan", "actions", 0, "events", 0, "radius"], 0), "less than or equal to the minimum of 0"),
    ("combat_actions-character", "combat_actions", f"{GAME}/combat/actions.json", "actions.json", lambda d: d["characters"].update({"tron": {"actions": []}}), "'tron' is not one of"),
    ("combat_actions-pebble-speed", "combat_actions", f"{GAME}/combat/actions.json", "actions.json", lambda d: d["characters"]["xiao"]["actions"][0]["events"][2].pop("speed"), "'speed' is required"),
    ("combat_actions-toan-aims", "combat_actions", f"{GAME}/combat/actions.json", "actions.json", lambda d: d["characters"]["toan"].update({"aimed_actions": []}), "'aimed_actions' is not a field here"),
    ("combat_actions-charge-not-ruby", "combat_actions", f"{GAME}/combat/actions.json", "actions.json", setin(["characters", "toan", "actions", 0, "events", 0, "charge"], "full"), "'charge' is not a field here"),
    ("combat_actions-spell-not-ruby", "combat_actions", f"{GAME}/combat/actions.json", "actions.json", lambda d: d["characters"]["xiao"]["actions"][0]["events"][2].update({"shot": "spell"}), "is not one of"),
    ("combat_actions-shot-kind", "combat_actions", f"{GAME}/combat/actions.json", "actions.json", lambda d: d["characters"]["xiao"]["actions"][0]["events"][2].pop("shot"), "'shot' is required"),
    ("combat_monsters-species", "combat_monsters", f"{EX}/gameplay/combat/monsters.json", "monsters.json", lambda d: d["monsters"].update({"vanilla:nobody": {}}), 'is not one of the 167 values'),
    ("combat_monsters-guards", "combat_monsters", f"{EX}/gameplay/combat/monsters.json", "monsters.json", lambda d: d["monsters"]["vanilla:cave_bat"]["guard"].extend([{"action": 1, "from": 0, "to": 1}] * 3), "is too long"),
    ("combat_monsters-window", "combat_monsters", f"{EX}/gameplay/combat/monsters.json", "monsters.json", lambda d: d["monsters"]["vanilla:cave_bat"]["body"][1].pop("to"), "'to' is"),
    ("combat_actions-shake-frames", "combat_actions", f"{GAME}/combat/actions.json", "actions.json", lambda d: next(e for a in d["characters"]["goro"]["actions"] for e in a["events"] if e["type"] == "shake").update({"frames": 1.5}), "is not of type 'integer'"),
    ("combat_actions-foreign-field", "combat_actions", f"{GAME}/combat/actions.json", "actions.json", setin(["characters", "toan", "actions", 0, "events", 0, "sound"], 400), "'sound' is not a field here"),
    ("qol_features-type", "qol_features", "port:datapacks/qol/gameplay/qol/features.json", "features.json", setin(["inventory_auto_repair"], "true"), "'true' is not of type 'boolean'"),
    ("dungeon_loot-missing-dungeon", "dungeon_loot", f"{GAME}/dungeon/loot.json", "loot.json", lambda d: d["dungeons"].pop(), "is too short"),
    ("dungeon_loot-chests", "dungeon_loot", f"{GAME}/dungeon/loot.json", "loot.json", lambda d: d["dungeons"][0]["chests"].extend(copy.deepcopy(d["dungeons"][0]["chests"]) * 3), "is too long"),
    ("dungeon_loot-missing-field", "dungeon_loot", f"{GAME}/dungeon/loot.json", "loot.json", setin(["dungeons", 2, "back_floor_clown"], None), "'back_floor_clown' is required"),
    ("dungeon_loot-unknown-item", "dungeon_loot", f"{GAME}/dungeon/loot.json", "loot.json", lambda d: d["dungeons"][0]["chests"][0]["items"].append("vanilla:no_such_thing"), "no item is called vanilla:no_such_thing", True),
    ("dungeon_loot_patch-missing", "dungeon_loot_patch", f"{EX}/gameplay/dungeon/loot.patch.json", "loot.patch.json", setin(["dungeons", 1, "dungeon"], None), "'dungeon' is required"),
    ("dungeon_loot_patch-range", "dungeon_loot_patch", f"{EX}/gameplay/dungeon/loot.patch.json", "loot.patch.json", setin(["dungeons", 0, "turned_down", "vanilla:carrot"], 150), "150 is greater than the maximum of 100"),
    ("dungeon_loot_patch-floor", "dungeon_loot_patch", f"{EX}/gameplay/dungeon/loot.patch.json", "loot.patch.json", setin(["dungeons", 0, "chests", 1, "floor"], "middle"), "'middle' is not one of ['lower', 'upper']"),
    # fishing
    ("fish-id", "fish", f"{GAME}/fishing/fish.json", "fish.json", setin(["fish", 3, "id"], "vanilla:fish_4"), "must be vanilla:fish_3"),
    ("fish-sizes", "fish", f"{GAME}/fishing/fish.json", "fish.json", lambda d: d["fish"][0].update(max_size=d["fish"][0]["min_size"]), "must be above min_size"),
    ("fish-missing", "fish", f"{GAME}/fishing/fish.json", "fish.json", setin(["fish", 0, "mardan_garayan"], None), "'mardan_garayan' is required"),
    ("fish-not-bait", "fish", f"{GAME}/fishing/fish.json", "fish.json", setin(["fish", 0, "food_affinity", 0, "bait"], "vanilla:fishing_rod"), "vanilla:fishing_rod is not a bait", True),
    ("fish-pull", "fish", f"{EF}/gameplay/fishing/fish.json", "fish.json", lambda d: next(r for r in d["fish"] if r.get("fight")).update(fight={"pull": 11}), "11 is greater than the maximum of 10"),
    ("fish_species-vanilla", "fish_species", f"{EX}/gameplay/fishing/species/chronicle.moon_trout.json", "vanilla.moon_trout.json", setin(["id"], "vanilla:moon_trout"), "does not match"),
    ("fish_species-text", "fish_species", f"{EX}/gameplay/fishing/species/chronicle.moon_trout.json", "chronicle.moon_trout.json", setin(["text", "fr_fr", "name"], ""), "should be non-empty"),
    ("fish_species-language", "fish_species", f"{EX}/gameplay/fishing/species/chronicle.moon_trout.json", "chronicle.moon_trout.json", rename(["text", "fr_fr"], "fr"), "key \"fr\": 'fr' is not one of"),
    ("fishing_places-range", "fishing_places", f"{GAME}/fishing/places.json", "places.json", setin(["places", 0, "fish_count"], 7), "7 is greater than the maximum of 6"),
    ("fishing_places-stage", "fishing_places", f"{GAME}/fishing/places.json", "places.json", setin(["places", 0, "bite", "stage"], "quick"), "'quick' is not one of ['retail', 'brisk']"),
    ("fishing_places-span", "fishing_places", f"{GAME}/fishing/places.json", "places.json", lambda d: d["places"][0]["bite"]["hook_ticks"].reverse() if d["places"][0]["bite"]["hook_ticks"][0] != d["places"][0]["bite"]["hook_ticks"][1] else d["places"][0]["bite"].update(hook_ticks=[30, 10]), "is below the fewest"),
    ("fishing_places-tension", "fishing_places", f"{EF}/gameplay/fishing/places.json", "places.json", lambda d: next(p["fight"] for p in d["places"] if p["fight"]["stage"] == "tension").pop("reel_speed"), "'reel_speed' is required"),
    ("fishing_places-id", "fishing_places", f"{GAME}/fishing/places.json", "places.json", setin(["places", 1, "id"], "vanilla:queens"), "'vanilla:matataki_1' was expected"),
    ("fishing_places-species", "fishing_places", f"{GAME}/fishing/places.json", "places.json", setin(["places", 0, "spawn", "fish", 0, "fish"], "chronicle:sun_trout"), "no species is called chronicle:sun_trout", True),
    ("fish_prizes-count", "fish_prizes", f"{GAME}/fishing/prizes.json", "prizes.json", lambda d: d["prizes"].pop(), "is too short"),
    ("fish_prizes-range", "fish_prizes", f"{GAME}/fishing/prizes.json", "prizes.json", setin(["prizes", 0, "price"], 32768), "32768 is greater than the maximum of 32767"),
    # quests
    # enemies
    ("enemy_floors-count", "enemy_floors", f"{GAME}/enemies/floors.json", "floors.json", lambda d: d["dungeons"][0]["floors"].pop(), "must list each of its 15 floors"),
    ("enemy_floors-unknown", "enemy_floors", f"{GAME}/enemies/floors.json", "floors.json", setin(["dungeons", 1, "floors", 0, 0], "vanilla:cave_bats"), "is not one of the 167 values allowed here"),
    ("enemy_floors_patch-ten", "enemy_floors_patch", f"{EX}/gameplay/enemies/floors.patch.json", "floors.patch.json", setin(["dungeons", 0, "floors", "2"], ["vanilla:cave_bat"] * 10), "is too long"),
    ("enemy_floors_patch-floor", "enemy_floors_patch", f"{EX}/gameplay/enemies/floors.patch.json", "floors.patch.json", lambda d: d["dungeons"][0]["floors"].update({"16": []}), "floor 16 is not one from 1 to 15"),
    # UI scenes and themes
    ("ui_scene-type", "ui_scene", f"{EX}/gameplay/ui/scenes/example.board.json", "example.board.json", text_edit('"type": "vbox"', '"type": "column"'), '"column" is not one of the 24 values'),
    ("ui_scene-own", "ui_scene", f"{EX}/gameplay/ui/scenes/example.board.json", "game.board.json", text_edit('"id": "example:board"', '"id": "game:board"'), "one of the game's own screens"),
    ("ui_theme-colour", "ui_theme", f"{EX}/gameplay/ui/themes/example.dark.json", "example.dark.json", text_edit('"font_color": "gold"', '"font_color": "purple"'), "purple"),
    ("quest-game-flag", "quest", f"{EX}/gameplay/quests/chronicle.bait_shop.json", "chronicle.bait_shop.json", text_edit('{ "set_game_flag": 300 }', '{ "set_game_flag": 8192 }'), "8192 is greater than the maximum of 8191"),
    ("weapons_patch-hole", "weapons_patch", f"{EX}/gameplay/items/weapons.patch.json", "weapons.patch.json", setin(["weapons", 0, "hole"], [1, 0, 0, 0, 0, 0]), "a hole may change its kind, not be moved or added"),
    ("quest-step", "quest", f"{GAME}/quests/carls_slingshot.json", "carls_slingshot.json", text_edit('"say": "carl.story"', '"sya": "carl.story"'), "No such step"),
    ("quest-stage", "quest", f"{EF}/gameplay/quests/rutys_rods.json", "rutys_rods.json", text_edit('"to": "offered"', '"to": "ofered"'), "ofered is not one of the quest's stages"),
    ("quest-text", "quest", f"{EF}/gameplay/quests/rutys_rods.json", "rutys_rods.json", text_edit('"label": "ruty.ask"', '"label": "ruty.asks"'), "no text called ruty.asks"),
    ("quest-condition", "quest", f"{EF}/gameplay/quests/rutys_rods.json", "rutys_rods.json", text_edit('{ "caught_a_fish": true }', '{ "caught_a_fish": true, "game_flag": 3 }'), "has too many properties"),
    ("quest-item", "quest", f"{EF}/gameplay/quests/rutys_rods.json", "rutys_rods.json", text_edit('"give_item": "chronicle:sea_rod"', '"give_item": "chronicle:sea_rodd"'), "no item is called chronicle:sea_rodd", True),
    ("quest-missing-stages", "quest", f"{GAME}/quests/carls_slingshot.json", "carls_slingshot.json", setin(["stages"], None), "'stages' is required"),
    ("quest-counter", "quest", f"{EF}/gameplay/quests/rutys_rods.json", "rutys_rods.json", lambda d: d["counters"][0].update(min_size=10), "fish_species counts by species alone"),
    # georama
    ("georama_parts-range", "georama_parts", f"{EX}/gameplay/georama/parts.json", "parts.json", setin(["towns", 0, "parts", 0, "part"], 24), "24 is greater than the maximum of 23"),
    ("georama_parts-elements", "georama_parts", f"{EX}/gameplay/georama/parts.json", "parts.json", lambda d: d["towns"][0]["elements"].append(copy.deepcopy(d["towns"][0]["elements"][0])), "element 0 is listed twice"),
    ("georama_parts-missing", "georama_parts", f"{EX}/gameplay/georama/parts.json", "parts.json", setin(["towns", 0, "elements"], None), "'elements' is required"),
    ("georama_atla-floor", "georama_atla", f"{EX}/gameplay/georama/atla.json", "atla.json", lambda d: next(r for r in d["dungeons"] if r["dungeon"] == "vanilla:divine_beast_cave")["atla"][0].update(floor=16), "16 is greater than the maximum of 15"),
    ("georama_atla-both", "georama_atla", f"{EX}/gameplay/georama/atla.json", "atla.json", lambda d: d["dungeons"][0]["atla"][0].update(part=1, element=1), "give only one of part, element"),
    ("georama_atla-dungeon", "georama_atla", f"{EX}/gameplay/georama/atla.json", "atla.json", setin(["dungeons", 0, "dungeon"], "owl_forest"), "is not valid here"),
    # packs' own files
    ("datapacks-path", "datapacks", "port:datapacks/datapacks.json", "datapacks.json", setin(["load_order"], ["qol", "../elsewhere"]), "does not match"),
    ("datapacks-version", "datapacks", "port:datapacks/datapacks.json", "datapacks.json", setin(["schema_version"], 2), "1 was expected"),
    ("modpack-kind", "modpack", "port:datapacks/qol/modpack.json", "modpack.json", setin(["kind"], "mod"), "'datapack' was expected"),
    ("modpack-range", "modpack", "port:datapacks/qol/modpack.json", "modpack.json", setin(["dependencies"], [{"id": "lures", "version": "^1.0.0"}]), "does not match"),
    ("modpack-joined", "modpack", "port:datapacks/qol/modpack.json", "modpack.json", setin(["dependencies"], [{"id": "lures", "version": ">=1.0.0<2.0.0"}]), "does not match"),
    ("dungeon_loot_patch-floor-key", "dungeon_loot_patch", f"{EX}/gameplay/dungeon/loot.patch.json", "loot.patch.json", setin(["dungeons", 2, "back_floor_chests", "255"], ["vanilla:carrot"]), "does not match"),
    ("modpack-both", "modpack", "port:datapacks/qol/modpack.json", "modpack.json", setin(["dependencies"], [{"id": "lures", "optional": True, "incompatible": True}]), "should not be valid under"),
    ("modpack-id", "modpack", "port:datapacks/qol/modpack.json", "modpack.json", setin(["id"], "Quality Of Life"), "does not match"),
    ("mod_report-kind", "mod_report", f"{EX}/save/mod_report.json", "mod_report.json", setin(["entries", 0, "kind"], "warning"), "is not one of"),
    ("dungeon_loot_patch-edit", "dungeon_loot_patch", f"{EX}/gameplay/dungeon/loot.patch.json", "loot.patch.json", setin(["dungeons", 2, "back_floor_chests", "lower"], {"append": ["vanilla:carrot"]}), "'append' is not a field here"),
    ("dungeon_loot_patch-dungeon", "dungeon_loot_patch", f"{EX}/gameplay/dungeon/loot.patch.json", "loot.patch.json", setin(["dungeons", 1, "dungeon"], "vanilla:shipwrek"), "is not valid here"),
    ("dungeon_loot_patch-twice", "dungeon_loot_patch", f"{EX}/gameplay/dungeon/loot.patch.json", "loot.patch.json", setin(["dungeons", 1, "dungeon"], 0), "is listed twice"),
    ("grass-height", "grass", f"{GAME}/visuals/grass.json", "grass.json", setin(["towns", 0, "height"], 2.0), "is greater than the maximum of 1.5"),
    ("grass-path", "grass", f"{GAME}/visuals/grass.json", "grass.json", setin(["paths", 0], 3), "is not of type 'string'"),
    ("copies-list", "copies", "port:datapacks/high_detail_meshes/copies.json", "copies.json",
     lambda d: d["copies"].update({next(iter(d["copies"])): "textures/b.png"}), "is not of type 'array'"),
    ("copies-path", "copies", "port:datapacks/high_detail_meshes/copies.json", "copies.json",
     lambda d: d["copies"].update({"textures/a.png": ["../outside.png"]}), "does not match"),
    ("vegetation-region", "vegetation", "port:datapacks/high_detail_meshes/gameplay/visuals/vegetation.json", "vegetation.json",
     setin(["crowns", 0, "region", 2], 1.5), "is greater than the maximum of 1"),
    ("vegetation-each-card", "vegetation", "port:datapacks/high_detail_meshes/gameplay/visuals/vegetation.json", "vegetation.json",
     setin(["crowns", 0, "each_card"], "yes"), "is not of type 'boolean'"),
    ("wind-gusts", "wind", f"{GAME}/visuals/wind.json", "wind.json", setin(["towns", 0, "gusts"], 1.5), "is greater than the maximum of 1"),
    ("wind-direction", "wind", f"{GAME}/visuals/wind.json", "wind.json", setin(["dungeons", 1, "direction"], [0.3, 0.1]), "is too short"),
    ("enemy_floors_patch-edit", "enemy_floors_patch", f"{EX}/gameplay/enemies/floors.patch.json", "floors.patch.json", setin(["dungeons", 0, "floors", "3", "add"], ["vanilla:nobody"]), "is not one of the 167 values allowed here"),
    ("lang-key", "lang", "port:lang/de_de.json", "lang/de_de.json", lambda d: d.update({"dun.script.d01.d01_3.mes.40000": "Hallo"}), "key \"dun.script.d01.d01_3.mes.40000\""),
    ("lang-value", "lang", "port:lang/de_de.json", "lang/de_de.json", lambda d: d.update({"options.example": 5}), "5 is not of type 'string'"),
    ("lang_patches-both", "lang_patches", f"{EX}/lang/patches/fixes.json", "lang/patches/fixes.json", lambda d: d["patches"][1].update(replace=[["Item", "Items"]]), "give only one of text, replace"),
    ("lang_patches-hash", "lang_patches", f"{EX}/lang/patches/fixes.json", "lang/patches/fixes.json", setin(["patches", 1, "original"], "0A1B2C3D4E5F6A7B"), "does not match"),
    ("lang_patches-find", "lang_patches", f"{EX}/lang/patches/fixes.json", "lang/patches/fixes.json", setin(["patches", 0, "replace", 0, 0], ""), "should be non-empty"),
    # player files
    ("config-range", "config", f"{EX}/save/config.json", "config.json", setin(["game", "map"], 4), "4 is greater than the maximum of 3"),
    ("config-typo", "config", f"{EX}/save/config.json", "config.json", rename(["video", "fullscreen"], "fulscreen"), "did you mean 'fullscreen'?"),
    ("config-case", "config", f"{EX}/save/config.json", "config.json", setin(["input", "glyphs"], "New"), "'New' is not one of ['new', 'original']"),
    ("config-comment", "config", f"{EX}/old_save/config.json", "config.json", text_edit("/* \"soft\"", "/ \"soft\""), "not JSON"),
    ("soundtrack-version", "soundtrack", f"{EX}/soundtrack/soundtrack.json", "soundtrack.json", text_edit('"version": 1', '"version": 2'), "1 was expected"),
    ("soundtrack-missing", "soundtrack", f"{EX}/soundtrack/soundtrack.json", "soundtrack.json", text_edit('"file": "intro.flac", ', ""), "'file' is required"),
    # custom weapons, attachments and build-up
    ("weapon-base", "weapon", f"{EX}/gameplay/items/weapons/blades.frost_dagger.json", "blades.frost_dagger.json", setin(["base"], "vanilla:weapon_dagger_broken"), "is not one of the"),
    ("weapon-file-name", "weapon", f"{EX}/gameplay/items/weapons/blades.frost_dagger.json", "blades.frost_daggers.json", None, "must be named for its ID"),
    ("weapon-abilities", "weapon", f"{EX}/gameplay/items/weapons/blades.frost_dagger.json", "blades.frost_dagger.json", setin(["abilities"], ["drain", "heal"]), "drain and heal cancel each other"),
    ("weapon-hole", "weapon", f"{EX}/gameplay/items/weapons/blades.frost_dagger.json", "blades.frost_dagger.json", setin(["holes"], [1, 1, 3]), "3 is not one of [1, 2]"),
    ("weapon-unique", "weapon", f"{EX}/gameplay/items/weapons/blades.frost_dagger.json", "blades.frost_dagger.json", lambda d: d.setdefault("traits", {}).update(unique={"instead": "vanilla:weapon_mallet"}), "is another character's weapon"),
    ("weapon-icon", "weapon", f"{EX}/gameplay/items/weapons/blades.frost_dagger.json", "blades.frost_dagger.json", setin(["icon"], "icons/frost_dagger.bmp"), "Should end in .png or .ktx2"),
    ("weapon-model-place", "weapon", f"{EX}/gameplay/items/weapons/blades.frost_dagger.json", "blades.frost_dagger.json", setin(["model"], {"hand": "models/frost_dagger.glb"}), "'hand' is not a field here"),
    ("weapon-link", "weapon", f"{EX}/gameplay/items/weapons/blades.frost_dagger.json", "blades.frost_dagger.json", lambda d: d["builds_into"].append({"weapon": "vanilla:weapon_mallet"}), "is another character's weapon", True),
    ("weapon-same-id", "weapon", f"{EX}/gameplay/items/weapons/blades.frost_dagger.json", "chronicle.glow_worm.json", setin(["id"], "chronicle:glow_worm"), "is a custom item too", True),
    ("attachment-base", "attachment", f"{EX}/gameplay/items/attachments/gems.ice_shard.json", "gems.ice_shard.json", setin(["base"], "vanilla:attach_synthesis_sphere"), "is not one of the"),
    ("attachment-roll", "attachment", f"{EX}/gameplay/items/attachments/gems.ice_shard.json", "gems.ice_shard.json", lambda d: d["stats"].update(speed=2), "can't have a stated value too"),
    ("attachment-range", "attachment", f"{EX}/gameplay/items/attachments/gems.ice_shard.json", "gems.ice_shard.json", setin(["elements", "ice"], 100), "100 is greater than the maximum of 99"),
    ("attachment-model", "attachment", f"{EX}/gameplay/items/attachments/gems.ice_shard.json", "gems.ice_shard.json", setin(["model"], {"held": "models/ice_shard.glb"}), "'held' is not a field here"),
    ("weapon_buildup_patch-twice", "weapon_buildup_patch", f"{EX}/gameplay/items/buildup.patch.json", "buildup.patch.json", lambda d: d["links"].append(copy.deepcopy(d["links"][0])), "is listed twice"),
    ("weapon_buildup_patch-remove", "weapon_buildup_patch", f"{EX}/gameplay/items/buildup.patch.json", "buildup.patch.json", lambda d: d["links"][1].update(needs={"attack": 10}), "a link to remove can't state needs"),
    ("weapon_buildup_patch-range", "weapon_buildup_patch", f"{EX}/gameplay/items/buildup.patch.json", "buildup.patch.json", setin(["links", 0, "needs", "ice"], 128), "128 is greater than the maximum of 127"),
    ("weapon_buildup_patch-unstated", "weapon_buildup_patch", f"{EX}/gameplay/items/buildup.patch.json", "buildup.patch.json", setin(["links", 0, "needs", "unstated"], "all"), "'all' is not one of ['target', 'none']"),
    ("weapon_buildup_patch-starting", "weapon_buildup_patch", f"{EX}/gameplay/items/buildup.patch.json", "buildup.patch.json", lambda d: d["links"][0].update({"from": "vanilla:weapon_crysknife", "into": "vanilla:weapon_dagger"}), "is a broken or starting weapon", True),
    ("weapon_buildup_patch-unknown", "weapon_buildup_patch", f"{EX}/gameplay/items/buildup.patch.json", "buildup.patch.json", setin(["links", 0, "into"], "vanilla:weapon_crysnife"), "no weapon is called vanilla:weapon_crysnife (did you mean vanilla:weapon_crysknife?)", True),
    ("item-icon", "item", f"{EX}/gameplay/items/custom/chronicle.glow_worm.json", "chronicle.glow_worm.json", setin(["icon"], "../icons/glow_worm.png"), "does not match"),
    ("config-pack-textures", "config", f"{EX}/save/config.json", "config.json", setin(["video", "pack_textures"], "half"), "is not valid here"),
    # sound
    ("sound_pack-load", "sound_pack", f"{EX}/sound/opdat/example.sound.json", "dungeon.sound.json", setin(["lists", 0, "load", 0, "bank"], None), "needs one of bank, sequence"),
    ("bank-loop", "bank", BANK, "bank.json", lambda d: d["vags"][0].update(loop_start=d["vags"][0]["loop_end"]), "must be below loop_end"),
    ("bank-path", "bank", BANK, "bank.json", setin(["vags", 0, "wav"], "../../elsewhere.wav"), "does not match"),
    ("sequence-kind", "sequence", f"{EX}/sound/opdat/example.sound/sequences/example.json", "example.json", setin(["songs", 0, "events", 0, "kind"], "sysex"), "'sysex' is not one of ['channel', 'meta', 'end']"),
    ("sequence-division", "sequence", f"{EX}/sound/opdat/example.sound/sequences/example.json", "example.json", setin(["songs", 0, "division"], 0), "0 is less than the minimum of 1"),
    ("sequence_volumes-type", "sequence_volumes", f"{EX}/sound/sound/tbl/sqtbl.json", "sqtbl.json", setin(["rows", 0, "volume"], "loud"), "'loud' is not of type 'integer'"),
    ("effect_volumes-typo", "effect_volumes", f"{EX}/sound/sound/tbl/setbl.json", "setbl.json", rename(["rows", 0, "volume"], "vol"), "'vol' is not a field here (did you mean 'volume'?)"),
]
