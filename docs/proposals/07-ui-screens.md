# 07. Mod screens built from the game's widgets

## The gap

A mod that adds a fish log, a bestiary, a pack options page or a quest tracker has to draw its own UI, or can't have one.
Noktus has a real UI framework, but packs can't use it.

## How other games do it

- **World of Warcraft:** the whole interface is built from frames in XML and Lua, and addons can build their own or
  replace the game's. This is the most extreme case. Players rebuild the entire UI.
- **Factorio:** mods create GUI elements from Lua (frame, flow, button, table, sprite, progress bar). Looks come from
  style prototypes, so mod windows match the game's.

The lesson: mods build screens from the game's own widgets, so they look and navigate like the game.

## What exists today

- **Noktus's `dc::ui` (docs/UI_FRAMEWORK.md, checked 2026-12-06):** Rect layout, BevelButton, ListView, ScrollBar and
  ConfirmModal, plus whole-screen pieces like Catalogue and Tracker. The Journal's Bestiary and Fish pages (2026-11-29)
  and the Georama request list are built on Catalogue, the chest tracker on Tracker. Data reaches them through callbacks
  a screen hands its composite, so the framework never knows what a fish is. None of it is open to packs: a pack can't
  add a Journal page. The item menu, shops, storage and the dungeon HUD are still retail's drawing.
- **What a pack can show today:** a quest document's steps put up pages of text and questions, and `open_shop` opens
  retail's shop screen with the quest's own goods, prices, keeper and lines (docs/QUEST_FRAMEWORK.md, section 5). A
  pack's floors and items show in the Bestiary and the bag because those read the data. The framework's window and
  button plates take PNG overrides (`textures/plates/ui_stone.png` and others), but from the `lang/` folders beside the
  game and in the save folder, not from packs (`LocalizeFindFile`, `port/src/localize/localize.hpp`).
- **Pack options:** a pack's switches are documents it ships (`qol_features`, `dungeon_rules`), which a player can't
  change in the game. The launcher's Mods page turns whole packs on and off and orders them; there is no page for a
  pack's own options.
- **MoonMod:** notices, choices, sheets and HUD bars from scripts.

## Proposal

Screens as data, built from `dc::ui` widgets and bound to game data. Scripts add behavior only when needed.

**A screen document:**

```json
{
  "schema_version": 1,
  "kind": "screen",
  "id": "mymod:fish_log",
  "title": "mymod.fish_log.title",
  "open_from": { "menu": "vanilla:camp_menu", "after": "vanilla:items", "label": "mymod.fish_log" },
  "layout": {
    "widget": "catalogue",
    "source": { "list": "fish_species" },
    "entry": {
      "icon": "$icon",
      "name": "$name",
      "detail": "$description",
      "hidden_unless": { "caught_species": "$id" }
    }
  }
}
```

**Sources** are named lists the engine offers: items, weapons, monsters, fish species, quests and their stages, georama
parts, and a tag's members if [04](04-tags.md) is built.

Entries use `$field` to show a field of each row.

`hidden_unless` takes a condition (the quest vocabulary, or [03](03-conditions.md)'s if built).

**A HUD element:**

```json
{
  "schema_version": 1,
  "kind": "hud_element",
  "id": "mymod:quest_tracker",
  "widget": "tracker",
  "anchor": "top_right",
  "source": { "quest": "mymod:greed" },
  "shown_when": { "dungeon_started": true }
}
```

**Pack options.** If a pack has a config, the game makes its options page automatically: toggles, numbers in a range and
choices, from a small schema in the pack.

**Scripts** can build the same widget tree and attach callbacks to buttons, for screens that do more than show data.

**Rules:**

- Everything draws through `dc::ui`, so controller focus, scaling and fonts work the same as in the game's screens.
- All text is language keys.
- There is no raw drawing; that belongs to [08](08-effects-and-materials.md).

## How to build it

1. **Widget factory:** build existing `dc::ui` widgets from JSON. Catalogue and ListView come first.
2. **Data source interface:** a few named lists, each a function that returns rows of fields. Catalogue and Tracker
   already take their rows through callbacks (`CatalogueSource`, `TrackerSource`), so this is a set of ready-made
   sources over those, starting with the Bestiary's and the Fish page's.
3. **Menu insertion points:** a short list of named places a screen can be opened from, starting with the camp menu.
4. **HUD layer** with anchors and `shown_when`.
5. **Pack options pages**, generated from the pack's config schema.
6. **Script-built screens.**

This is best done after the UI restructure settles, so the widget names it publishes are the final ones. On 2026-12-06
the framework's cleanup and phases (docs/UI_FRAMEWORK.md, sections 14 and 15) are still proposals.

## How to test it

- **Validator:** checks widget names, source names, `$fields` against each source's fields, and that every language key
  exists in the pack's `lang` files.
- **Screenshots:** the proposed `--menu <id>` hook opens a screen directly (today only `--town-menu N` opens a few
  town screens). The game's `--screenshot` takes it and
  a `tools/harness` scene keeps a picture per test screen.
- **Navigation:** an input script walks the screen with the pad and checks the focus order.

## Effort and risks

- **Effort:** 1 to 2 weeks for steps 1 to 4, after the UI framework settles.
- **Risk:** publishing widget names early, then changing them. Wait for the restructure.

## Works with

- [03](03-conditions.md) and [04](04-tags.md): conditions and tag sources.
- [06](06-object-data.md): showing per-object data.
- [09](09-mod-conflicts.md): a mods screen showing the conflict report.

## Open questions

- Which menus should take mod entries?
- Should packs be allowed to change the game's own screens, WoW style, or only add new ones?
