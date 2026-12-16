# UI Framework (`dc::ui` Namespace)

**Status: in use, with a proposal.** The framework exists and draws a number of the port's screens
(section 3). This document describes it as it is and proposes where it goes next: what it is for,
the rules every screen built on it follows, a cleanup of what has piled up in it, and the order in
which retail's screens move onto it. Sections marked **Proposal** are not built yet.

---

## 1. Goals

- **Native look.** A screen on the framework looks like Dark Cloud: retail's own pictures where
  they exist, and where they don't, lettering and surfaces made to match them (section 7).
- **Parity.** A retail screen moved onto the framework keeps retail's layout, controls, sounds,
  timings and results, in every language, and is compared with retail before the old one is retired
  (section 4).
- **What retail can't do.** Mouse and pointer input, layouts that hold at any window size and
  aspect, text in any language without repainting pictures, and content retail never had (custom
  items, quests, new options).
- **Extendable.** A new screen or a new row costs a declaration, not a copy of retail's drawing
  code. The framework holds no screen's content (section 5), so adding a screen never changes it.
  The screens a remaster would add are built on it (section 11).
- **Off the GS, looking the same.** The framework draws with the port's own renderer, not by
  imitating the GS: retail's look is worked out from what the GS did (section 7) and then drawn the
  modern way, so a screen looks identical without carrying the PS2's drawing model along.

---

## 2. Should every retail screen move onto it?

The direction is that the framework eventually draws all of the game's menus, replacing retail's
drawing and input code for them. That is a sound direction for a modernisation, with three
conditions.

**Screens move when they need to, not in a sweep.** Each retail screen is thousands of lines that
work (`battlemenu.cpp`, which holds the item menu, has 61 item-range comparisons and 98 per-item
`case` labels). Rewriting
one costs a lot and risks small losses of parity, so a screen moves when something needs it: mouse
support, a layout that breaks at some aspect, text retail painted, or content retail can't show
(the item framework's custom items are the largest, its section 11). A screen nothing needs keeps
retail's code, the port's fork of it (`port/src/game`), which draws as retail did.

**The framework owns behaviour; retail's art stays where it exists.** The port has already learned
this once: #210 retired the port's redrawn weapon status numbers and powder panel and went back to
the game's own sprites, because they are the most faithful copy of themselves. So a screen on the
framework draws retail's pictures (`TextureButton`, the menus' frames and icons) wherever retail has
one, and generates lettering or surfaces only for what retail has no picture of: a new word, another
language, a custom item.

**Some of the game's UI is not a menu.** The message windows and speech bubbles are the game's text
renderer, which Chronicle Sharp already draws (docs/LOCALIZATION.md); cutscene text and anything
drawn in the 3D world stay with the game. The framework is for menus, boards and HUD panels.

---

## 3. Today

### Screens on the framework

| Screen | Unit | Uses |
|---|---|---|
| Battle menu ring, captions, Save/Load and Quit modals | `port/src/battlemenu/main_ring.cpp` | `Label`, `HelpBox`, `ConfirmModal`, `Cursor` |
| Weapon menu, its buttons and help | `port/src/battlemenu/weapon_menu.cpp` | `BevelButton`, `TrackerWindow`, `HelpBox`, `Label`, `WrapText` |
| World map and leave-dungeon prompt | `port/src/battlemenu/move_menu.cpp` | `ConfirmModal`, `Cursor` |
| Journal: manuals and chest tracker | `port/src/game/menu_manual.cpp`, `port/src/ui/journal_chest.cpp` | `Tracker` (section 11) |
| Georama menu: main menu, Analysis page and request list | `port/src/game/editmenu.cpp`, `port/src/ui/georama_requests.cpp` | `HelpBox`, `Label`, `Catalogue` (section 11) |
| Options | `port/src/options/` | `TabPlate`, `TextureButton`, `ScrollBar`, `Cursor`, `Label` |
| Villager conversation hub | `port/src/dialog/npc.cpp` | Retail's message window (`ClsMes`), and a pack's scenes in its place |
| Title menu and its Exit confirmation | `port/src/title/title_menu.cpp` | `Label` (`FontWeight::Title`), `ConfirmModal` |
| Event item board: an event's items, fishing's bait, the rods | `port/src/game/menu_save.cpp` | `SlotGrid`, `MenuHand`; drawn by a scene of the game's (`game:event_items`) |
| Fish exchange and fishing records | `port/src/game/shop.cpp` | `ListCursor`, `MenuHand`; drawn by scenes of the game's (`game:fish_exchange`, `game:fish_records`) |
| Dungeon floor select | `port/src/game/menu_dungeon.cpp` | A scene of the game's (`game:floor_select`); `Picture` (`DrawScreen`), `MenuHand` (where the hand is, for the mouse), `ScreenFill`, `Label` |
| Language select | `port/src/game/langset.cpp` | A scene of the game's (`game:language_select`), `MenuPointer` |

The event item board, the fish exchange and the fishing records moved for the fishing framework, and
draw as retail's did pixel for pixel, every state of them compared on one renderer (section 4): the
fishing UI is the framework's whether Enhanced fishing is installed or not. Fishing's questions, the
sign's and Circle's, are the town scripts' own, asked by the dialog framework in their windows
(docs/DIALOG_FRAMEWORK.md, "A town script's question").

The floor select moved to warn of the floors that limit the party (docs/DUNGEON.md, "Floor select"),
compared the same way from a save (`--town-dungeon`, docs/PC.md "Test hooks"): fading in and out,
moving, paging and scrolling with rows clipped at the board's edges, every dungeon. It draws as
retail's did except for the warnings and the mouse.

The language select moved so the mouse can choose a language: its bands are retail's `lang_set` picture,
each drawn where it lies in the picture, and the same places tell the mouse which language it is over (a
hover moves the cursor, a left click chooses, the wheel moves as Up and Down do; retail's screen plays no
sound, and nor does this). While the mouse is in use, the title's hand (`icon01`, the same picture in every
language's title pack, taken from the English one) shows where it points; with the pad, nothing differs from
retail. A button held through the fade keeps the screen dark until it's let go. Compared from a start with no
language set, two builds on one renderer: fading in, settled, moved down twice, wrapped up from the top and
fading out, pixel for pixel.

Still retail's: the save and load boards (`DrawMenuSave`, port-drawn but copied from retail), the
item menu, shops, storage, the Georama menu's Config/Assembly and Move/Remove pages and the dungeon
HUD.

### What the code holds

```text
port/src/ui/framework.hpp       umbrella header
port/src/ui/framework/
    types.hpp      palette constants, metrics, Alignment, FontWeight, Anchor, Rect
    text.hpp       TextStyle, Label, WrapText, ReadyGameText, DrawTextBox, DrawCounter
    surfaces.hpp   WindowPreset, TrackerWindow, HelpBox, TabPlate, Divider
    buttons.hpp    ButtonPreset, ButtonStyle (Thick, Thin), BevelButton, DrawPaintedPlate, TextureButton
    widgets.hpp    ItemIcon, Picture, ScreenFill, ClippedRows, Cursor, MenuHand,
                   ListCursor, SlotGrid, Brackets, ScrollBar, ProgressBar, MenuHeader
    dialogs.hpp    DialogBox, ConfirmModal, ListView
    tracker.hpp    Tracker, TrackerSource, TrackerRow, TrackerTally (section 11)
    catalogue.hpp  Catalogue, CatalogueSource, CatalogueEntry, CatalogueDetail (section 11)
    *.cpp          their implementations, and internal.hpp (ui::detail)
```

`DialogBox` and `MenuHeader` have no caller yet; section 14 says why they stay. What else had none was removed on 2026-12-13
(section 14).

---

## 4. Moving a retail screen onto the framework

Each move is its own pull request and follows the same steps.

1. **Record retail.** Captures of every state of the screen on a real GPU (not lavapipe, section 7),
   in each language, with the textures it draws (`DC_TEXTURE_DUMP`) and the draw calls
   (`DC_SPRITE_TRACE`). They stay on the developer's machine: they are disc content.
2. **List what it does.** Controls, sounds (which effect, on which press), timings and animations,
   what each action changes, what the mouse should do. This list is the parity check.
3. **Build it on the framework,** drawing retail's pictures where they exist (section 2).
4. **Compare.** Side by side with the captures, state by state and language by language, and every
   item of the list from step 2. Where the move keeps retail's pictures, the strictest comparison is
   two builds on one renderer: the test hooks reach a screen from a save (`--jump load:<slot>` or
   `autosave`, `--town-menu`, `--town-event`, and scripted input; docs/PC.md, "Test hooks"), the
   build before the move and the build after capture every state, and the images match pixel for
   pixel. The fishing screens moved that way.
5. **Switch and retire.** The retail function is replaced in its game unit (`port/src/game`), or its
   callers are for a `static` one, only once the comparison holds.

---

## 5. Layers and what belongs here

- **The framework draws with the game's services**: its textures and sprites, the menus' frame
  (`DrawMenuWaku`), colour gradients, menu sounds, pad input and the text renderer. It includes the
  game headers for those.
- **It holds no screen's content or state**: what a screen says, when, and in which order belongs to
  the screen. The battle menu's ring text is `port/src/battlemenu/strings.cpp`; each screen's
  translation keys live with that screen.
- **Other frameworks use its public headers only.** Everything is in one codebase, so this isn't
  about a boundary between projects: `port/src/ui/framework/internal.hpp` is the framework's working
  detail (game headers, texture blocks, helpers) that it changes freely, and a unit reaching into it
  breaks without warning when it does. A unit outside the framework that draws a `Label` on the game's
  renderer between its own pictures readies the message texture with `ui::ReadyGameText()` (the dialog
  framework does).
- `ui::DrawPaintedPlate` recognises retail's painted plates by texture name inside the framework,
  which this rule would put in a module above it. It is left where it is by decision (it is
  Tororoi's, works, and moving it changes nothing anyone sees).

---

## 6. Text

### Fonts

`port/src/text/captionfont.{hpp,cpp}` and `port/src/text/caption_text.{hpp,cpp}` keep four TrueType font
slots, switched with `capfont::UseFontSlot`:

| Slot | Font | `ui::FontWeight` | Draws |
|---|---|---|---|
| 0 | `ChronicleSharp-Bold.ttf` (`lang/font.ttf`) | `Normal`, `Bold` | the text the port draws from a font, menu captions, the name alphabet |
| 1 | `ChronicleSharp-Regular.ttf` (`lang/font_thin.ttf`) | `Thin` | the weapon menu's buttons, area cards, the floor select's boss names |
| 2 | `SourceSansProSemibold.ttf` (embedded, or `lang/`) | `Status` | the weapon status abbreviations and numbers the port draws |
| 3 | `ChronicleTitle-Bold.ttf` (embedded) | `Title` | the title menu's rows, in Chronicle Title Bold (Regular, to come, is PUSH START BUTTON's): retail's painted capitals fitted into the font, the letters the painting lacks built by its rules, spaced by the usual method for capitals (`tools/font/README.md`) |

`tools/font/README.md` has each font's origin and licence.

### Two renderers, chosen explicitly (**Proposal**)

`Label` draws with one of two renderers: the game's own text renderer (retail's glyph sheet, or
Chronicle Sharp's sheet in its place) or the TrueType renderer (`caption::DrawLine`). Today the
choice is implicit: a label at scale 1, `FontWeight::Normal`, no custom colour and no outline gets
the game's renderer, and changing any of those switches it to TrueType, so the same label changes
look when its size changes.

**The goal is one renderer:** Tororoi's lettering (`caption::DrawLine` with Chronicle Sharp and the
other slots), which is the port's standard for text quality. The game's renderer is only still needed
for labels whose text carries the game's control codes (`{cyan}`, `{page}`, button glyphs), which the
TrueType path doesn't read yet. So:

1. **Now:** `TextStyle` gains a `renderer` field (`GameText` or `Font`) and the silent switch goes.
   Every existing call site is set to the renderer it draws with today, found by the same rule, so
   nothing anyone sees changes.
2. **Then:** the TrueType path learns the control codes the framework's labels use, the call sites
   move to `Font`, and `GameText` is left to retail's own windows (which Chronicle Sharp already
   draws), outside the framework.

**Two things the lettering does that a screen must know.** It sets letters ink to ink, each letter's
drawn width plus a gap, which is how it fits retail's painted slots. A letter's drawn picture carries a soft edge a
window pixel wide, whose share of a logical pixel shrinks as the window grows, so this spacing tightens on larger
windows; `ink_spacing` sets letters by their outlines instead, the same at any size; a line drawn as typeset text
(the title rows) is placed by its first letter's side bearing, so a flat E stands a little right of a
round C or O as a typesetter sets them. It kerns when a style asks (`kern`, the strength of the font's
own kerning, from its kerning table or GPOS pair kerning), measuring and drawing alike, so a kerned
label still aligns. **Proposal:** the unified renderer gains full typeset spacing (the font's advances
and bearings) as an option for typeset looks. And its alpha darkens the letters by
default, so its passes (shadow, rim, face) don't show through each other; `see_through` makes the
alpha transparency instead, as retail's sprites fade (section 7).

### Effects

`TextStyle` and `DrawScaledText` (`port/src/ui/framework/text.cpp`) support:

- **Recessed** (`recessed`): the label stamped into a button's surface, a catch-light below right and
  a cast shadow above left, coloured per button preset. Used by `ButtonStyle::Thick`.
- **Raised bevel** (`raised_bevel`): an extruded body under the face with a dark outer stroke, the
  stock weapon status digits' look.
- **Top-lit gradient**: every `Status` label is lit from the top (a cached 2x16 fill field from a
  pale highlight into the label's colour).
- **Painted** (`painted`): the weapon buttons' lettering, cream with no outline over a soft brown
  halo. With `ButtonStyle::Thin`, a word the game paints is drawn letter for letter as painted
  (`caption::DrawButtonWord`) and any other word gets the same lettering fitted to the plate: one
  look, whatever the word or language. Painting a word's halo costs more than a frame at 4K, so
  `caption::PaintButtonWordsAhead` paints every word, plain and pressed, on other threads as the game
  starts, and again when the window's size, the UI scale or the fonts have changed and held for a
quarter of a second. A word is set on the
  screen's pixels letter by letter, so where it starts within a pixel changes its picture: each way
  a word at whole logical pixels can fall is painted (four at 4K). A word at another place, one
  sliding in, is painted as it's first drawn. The plates' textured surfaces are made ahead the
  same way (`ui::MakeButtonSurfacesAhead`).
- **Kerning** (`kern`): the font's kerning, at the given strength (0, the default, for none).
- **Ink spacing** (`ink_spacing`): letters set by their outlines rather than their pictures, measuring and drawing
  alike, so the spacing is the same at any window size. Off by default; the title rows use it, their spacing being
  exact kerning.
- **Halo** (`halo`, `halo_strength`): the soft black stroke retail's painted lettering sits in, darkest
  against the letters and fading as it reaches out; four dark outlines, each wider and fainter, under
  the letters. Strength 1 is all but black next to the letters.
- **Weight and spacing:** `Bold` thickens the main font (weight 1.1) by stacking offset copies, which
  also makes it more opaque than its alpha; `Title` is drawn as its font is, its weight made in the font.
  `letter` adds to the gap between letters.

---

## 7. Matching retail's 2D look

When the framework draws something retail drew as a picture (a painted word, a plate, a menu row),
its colour and opacity are worked out from what the GS did with that picture, not judged by eye.
Two rules of the GS decide most of it:

- **0x80 is 1.0, and texels can go to 0xFF.** Vertex colour and alpha, and texel alpha, are all in
  GS units, where 0x80 is full. The GS multiplies texel by vertex and divides by 0x80. Many of
  retail's painted pictures carry texel alpha 0xFF, twice full, so the alpha the game passes is
  doubled: a sprite drawn at "32" over 0xFF texels is half opaque, not a quarter.
- **Past full, the port shows the picture's own colour.** On the GS a result above 0x80 can overshoot
  (`Cd + (Cs - Cd) * As / 0x80` is `2 * Cs - Cd` at twice full), but in the port retail's doubled
  pictures drawn at full show their texels' own colour: the title's selected row measures exactly its
  painting's cream on a real GPU. Match that, not the arithmetic.

**Finding the numbers.** `DC_TEXTURE_DUMP=<dir>` writes every texture as the renderer holds it, alpha
in GS units (255 in the PNG is 0xFF, not 0x80). Read the picture's texel colour and alpha there,
take the alpha the game draws it at (its `set2DSprite` or `DrawMenu2DSprite` call), and compute the
result. Then check it against a capture of retail on a real GPU (the retail drawing is in git
history, or on a PS2 or in PCSX2). Don't calibrate colour from a headless lavapipe screenshot alone:
one of retail's title rows came out there at about half the brightness a real GPU shows, for a
reason not yet known.

**The port's own textures don't.** The glyph atlas and the framework's generated surfaces are ordinary
textures, full coverage opaque. One trap when judging them: anything drawn as several overlapping
copies (the renderer's `Bold` thickening stacks five) is more opaque than its alpha says.

**Worked example: the title menu.** Retail's rows (`start3`) are cream letters, (226, 253, 210), at
texel alpha 0xFF, drawn at 128 when selected and 32 when not. The selected row shows the cream itself;
the others are the cream at half opacity, see-through, with no shadow. The font's rows do the same, in Chronicle Title, whose capitals are the painting's letters: every row in a
3.75-pixel halo at strength 0.55, the selected one the cream at full strength, the rest cream and
see-through, each row placed by its first letter's side bearing, capitals 16.7 tall as the English rows' are. The unselected rows are drawn at three quarters of the half
the arithmetic gives: the painting's strokes are softer than the font's, so less of each letter is at
full strength, and on a real GPU half reads too bright. That last figure is judged, not computed.

---

## 8. Looks (**Proposal**)

Today every screen sets its own `TextStyle` and `ButtonStyle` numbers, so nothing says in one place
"this is the menu caption" or "this is the title row", and nothing records which retail picture each
was matched to. The title rows were first guessed for that reason.

A **look** is a named, documented style: what it draws, the renderer and font, its colours, size and
effects, and the retail picture it matches (texture, texel rectangle, the alpha the game draws it at,
the measured values and how they were found). The looks live in one unit
(`port/src/ui/framework/looks.cpp`), and a screen asks for one by name:

```cpp
ui::Label(LocalizeText("title.menu.start", "START"), ui::Look::TitleRowSelected).Draw(x, y, alpha);
```

The first looks are the ones the port already draws: menu caption, title row (selected and not),
weapon button word, modal text, help text, the dialog hub's choices, the journal's progress label.
`TextStyle` stays underneath for one-offs, and a one-off used twice becomes a look.

Looks are what makes "native" checkable: a look either cites the retail picture it reproduces, or
says it is the port's own (a widget retail never had) and which retail look it follows.

**Themes.** Looks are looked up through a registry, so a theme is a set of looks under the same
names, and a screen never names a theme. The retail theme is the default and the reference every
other theme is measured from; it is the only one this proposal builds. A theme that leaves a look out
falls back to the retail theme's, so a theme can change a few looks without restating the rest, and a
theme from a newer version of the port still loads.

---

## 9. Widgets and layout

- **Coordinates** are the game's 640x480 logical space; the 2D mapping (docs/PC.md, "Window aspect")
  places it on the window. Retail laid many screens out for NTSC's 448 rows and lowered them by 16
  on PAL; a screen moved from retail keeps retail's positions and that lowering where it applies.
- **`Rect`** carries layout: anchoring, insets, splits and rows.
- **Surfaces:** `TrackerWindow` draws the procedural `BlueStone` and `Paper` windows (periodic noise
  with bevelled rounded-box edges, cached by size and preset; PNG overrides at
  `textures/plates/ui_stone.png` and `ui_paper.png`) and the dark translucent box; `HelpBox`,
  `TabPlate`, `Divider` and the stone banner (`DrawStoneBanner`, from `wepstatus`).
- **Buttons:** `BevelButton` with the procedural plates (`Terracotta`, `AmberGold`, `StoneGreen`,
  `SlateBlue`), `ButtonStyle::Thick` (recessed lettering) and `Thin` (painted lettering, section 6),
  pressed or not; `TextureButton` for a button that is a retail picture. The plates' size: 96 by 24
  logical pixels visible (96 by 32 with the shadow margin), 26 between rows.
- **Widgets:** `Cursor` (the framework's hand, with its swing), `Brackets` (the pulsing selection
  brackets), `ScrollBar`, `ProgressBar`, `ItemIcon`, `DrawCounter`.
- **Retail's own:** for a screen that looks as retail's does, services that keep its ways: `Picture` (a picture of the game's over
  the whole screen, and a wide window's sides filled from its edges) and `MenuHand` (the menus' hand, `DrawMenuObjectVibe`, easing a
  quarter of the way a frame). The pictures themselves are the screens' scenes' ("The game's screens"). `ListCursor` moves through a list board as retail's lists do (a row, a page of
  five, the view a row past the end after a page down, the hand easing in whole pixels and resting
  three short), and `SlotGrid` through an item board's slots (no wrap, empty slots included, the
  rows easing a quarter of the way). Both keep retail's quirks, because a player sees them.
- **Dialogs:** `ConfirmModal` (a box and the game's yes/no plates).

### Hit-testing

**Every widget that draws something clickable says where it is, from the layout it draws with.**
`ConfirmModal::Hit` and `ConfirmModal::ButtonRect` are the first: the box grows with its text, so its
buttons move, and the mouse and the hand's first position read them rather than copies of the
coordinates. `SlotGrid::Hit` and `ListCursor::Hit` answer from where the slots and rows are drawn
that frame, the easing included, so the item board, the fish exchange and the fishing records find
what the eye sees. **Proposal:** the rest follow as their screens move (`ListView::HitTest` exists), and
`port/src/ui/menu_mouse.cpp` (1,200 lines, most of them screens' coordinates kept a second time) shrinks
as each screen's widgets answer for themselves.

---

## 10. Input and sounds

Screens read the pad (`GamePad`) and the pointer (`MenuPointer`: a hover moves the game's own cursor,
a left click presses Cross, a right click Circle). Retail plays different effects in different
places: the menus' `ComMenuSePlay`, the title's own `TiPlayVolSE` set. **Proposal:** a screen hands
its widgets its sound set, so a `ListView` on the title plays the title's cursor sound and in the
pause menu the menu's, without either knowing where it is.

---

## 11. New screens (**Proposal**)

Once retail's menus are on the framework, it carries the screens a remaster adds. The ones planned or
likely so far: a bestiary, an achievement tracker, a fish tracker (with the fishing framework), custom
tutorials, and more manual and journal entries; quests' screens and the item framework's custom items
already lean on it.

Most of them are one of three shapes, so the framework gains them as composites built from its
widgets, each with retail's look:

- **Catalogue** (built: `ui::Catalogue`, `port/src/ui/framework/catalogue.hpp`): a list of entries on
  the left (a `ListView`, which scrolls and follows the mouse's hover) with an optional tally under it,
  and the selected one's detail on the right, on the tracker's paper under its banner. The detail is a
  heading, a status line in its own colour, and pages, each a title over wrapped text, with a "< 1/3 >"
  indicator when there is more than one. A label is coloured by its entry's state (green done, white
  not, grey not there yet) and squeezed, as the battle menu's captions are, when it is too long. Up and
  Down choose, Left and Right turn the pages, Circle backs out; `EntryAt` and `PageArrowRect` say where
  the mouse hits. The Georama menu's request list is the first; the journal's bestiary
  (`port/src/ui/journal_bestiary.cpp`, on `journal/bestiary.hpp`'s records of the monsters met) and
  fish page (`port/src/ui/journal_fishing.cpp`, on the fishing framework's records and spawn stages)
  follow. An entry not met yet is "???". Still to come: a picture or model of the entry. An item
  catalogue.
- **Tracker** (built: `ui::Tracker`, `port/src/ui/framework/tracker.hpp`): groups of goals with
  progress, on paper under a stone banner. The groups are listed on the left with every group's tally
  beneath; the selected group's rows (an item icon, a label, a tally), its tally and a progress bar are
  on the right, with an optional filter line above. Up and Down choose a group, Cross or Square turns
  the filter, Circle backs out; `GroupRect` and `FilterRect` say where the mouse hits. A screen hands it
  a `TrackerSource`: its strings and callbacks for the groups, their rows and tallies, and which groups
  are not reached yet (drawn grey; the chest tracker names them "???", with no rows and no tally, so its
  world total counts the towns reached). The journal's
  chest tracker is the first, moved onto it unchanged (identical captures, state by state). Achievements,
  collections, the Georama reward checklist.
- **Pages:** paged text and pictures turned as the manuals are. Tutorials, journal entries.

The data comes from what owns it (the bestiary's from the monster table, the enemies' floor lists,
docs/ENEMIES.md, and the journal's records; the fish page's from fishing) through the callbacks a screen
hands its composite, so the UI framework never knows what a fish or an enemy is.

## 12. PS2 texture state

- Before drawing paletted PS2 menu sprites (`StayTex`, `DrawMenuWaku`, `WepStatus`, the character
  faces), call `setbilinear(0)` and `MenuTextureReload(BtlMenuReadBlock)` (or the PAL extension block
  for `wepstatus`), so bilinear filtering doesn't bleed the colour-key texels.
- Call `MenuTextureReload(0x1A)` before drawing `GameText` or a `Label` on the game's renderer.
- `DrawMenu2DSprite` (`port/src/game/menu_draw.cpp`) clamps a 1:1 sprite whose texel rectangle is 1 or 2
  rows taller than its screen rectangle, as retail's often are, so it doesn't sample the next sprite
  in the atlas at scaled resolutions; the completed Georama plate is trimmed to 119 rows for its
  gauge cap.

---

## 13. Notes on the screens built on it

- **Battle menu captions** keep retail's sizing (`kEm = 25`, outline 1.6, least shrink 0.62). The
  town's `SAVE/LOAD` caption is wider than the painted `SAVE` label it replaces, so its box takes
  `QUIT GAME`'s width (icon 12) and `SetRingCursor` widens the selection frame to match.
- **In-game Save/Load:** the town ring's Save entry opens a `ConfirmModal` (Save, Load). Loading
  opens `InitMenuSave(SAVE_MENU_MODE_LOAD, ...)`; once the save is read, the menu closes
  (`StepInGameLoadMonitor`) and the main loop takes the request (`TakeBattleMenuLoadRequest`) and
  reloads the saved area as a load from the title would.
- **Quit** asks, then goes back to the title through `TakeBattleMenuTitleRequest` (docs/PC.md, "The
  title menu, Exit and Quit").
- **Georama requests:** Square on the Analysis page opens the list; Cross and Circle leave the page as
  in retail. It holds the parts `CEditGround::RequestCheck` tests in the town, each with its state as
  retail keeps it (`request[part]`, cleared while the part is incomplete). Once a building stands in
  the town whole, its pages are the villagers living there who are back in town (by the villager
  table's home part and the part's element for them), each with their request once they have said it
  (`port/src/journal/heard.cpp`): retail's line from the town's talk messages, a page for each of the
  message window's, the hero's name filled in. Names are the game's own messages.
- **Georama menu:** the main menu and the Analysis page keep retail's pictures (the icons, the
  selection frame, the hand, the bars and headings), which the pictures-first rule (section 2) asks; the
  icon's help is the town ring's `HelpBox`, filled from retail's own help message (`allmenu.mes`, the
  first line the title), so every language has retail's wording. Captures match retail's state by state
  except that box. The icon rows and the Analysis headings say where they are (`IconRow`,
  `AnalyzeHeadingRect`), which the menu's mouse reads (docs/PC.md, "The mouse in the pause menu").
- **The stone banner outside the battle menu:** its picture (`wepstatus`) is in the battle menu's pack,
  and only the battle menu loads it. A screen drawn elsewhere loads it into a block of its own with
  `TrackerWindow::LoadStoneBanner` and lets it go with `ReleaseStoneBanner`; the request list uses the
  Georama menu's page block, free while the Analysis page is up.
- **Floor select:** its rows slide under the board's edges, so its pictures are cut at them (`rows`, and `ClippedRows` where a
  digit is drawn a row shorter than its picture), as retail's `MenuTextureClip` cut them, quirks included (a floor's
  number shows by what's left of its name). Text cannot be clipped, so a floor's `!`
  shows only while its row is wholly on the board.

---

## 14. Cleanup

Measured against the goals: what a parity replacement of retail's screens needs stays and is
finished; what nothing needs goes. **Done 2026-12-13** for the removals and the private header:

| Item | Decision | Why |
|---|---|---|
| `ListView` | keep, finish with its users | every list retail has (items, shops, storage, save boards) is one; its first user is the catalogue, whose list sits clear of the scroll bar and whose bar draws a plain thumb where the options menu's pictures are not loaded |
| `DialogBox` | keep, finish; `ConfirmModal` becomes a two-option `DialogBox` | one dialog implementation, not two |
| `MenuHeader` | keep until the pages it heads move | a page header with the ring's icons; checked against retail when first used |
| `DrawTextBox`, `Label::DrawInRect` | keep | the fishing fight's "Hit" and arrows use them (2026-12) |
| `DrawStatus*` | removed | #210 went back to retail's sprites for the status numbers, which is the rule (section 2) |
| `LayerQueue`, `ZLayer`, `DeferDraw` | removed | no screen draws out of order; retail draws in order |
| `SubWindow`, `PaperWindow`, `Window` | removed | wrappers of `TrackerWindow` and `Rect` no screen used |
| `Label::DrawCenteredInRect`, `DrawAnchored`, `DrawWithStroke`, `DrawWrapped` | removed | unused; `Rect` anchoring and `WrapText` cover them |
| `BLUE_STONE_MENU`, `PAPER_MENU`, `DARK_TRANSLUCENT_MENU` | removed | aliases; the one use takes `WindowPreset::BlueStone` |
| `metrics` | the thirteen nothing read removed | |
| `ui::detail` reached from `dialog/framework.cpp` | `ui::ReadyGameText()` (section 5) | the private header stays private |
| Implicit renderer choice | explicit, with the one renderer (section 6) | its rule reads values set at run time (a scale variable that is sometimes 1); marked by hand now, a site could change unseen |
| Screens' own `TextStyle` numbers | looks (section 8), made as screens move | |

Nothing removed changed what any screen draws.

---

## 15. Phases (**Proposal**)

Each is its own pull request.

1. **Cleanup:** the removals of section 14, the explicit renderer, and the private header kept
   private. Nothing visible changes.
2. **Looks:** the registry and the looks the port already draws; screens switched to them.
3. **Save and load boards** on the framework, with `ListView` finished on them (roadmap: the Main
   Menu's load screen; the item framework's orphan "!" mark draws on these boards).
4. **Item screens** with the item framework's phase 3 (its section 11): the item menu, then storage,
   the shops and the item picker, each following section 4.
5. **The rest,** screen by screen, as each needs it.
6. **New screens** (section 11), after retail's menus, the item framework and the fishing framework:
   the composites first, then the screens on them (the bestiary and fish page are built).

---

## 16. Tests (**Proposal**)

The framework has no tests today: laying text out needs the fonts. Layout is pure arithmetic once text
widths are known, so the layout code takes a text measurer, and tests give it fixed widths: where
`ConfirmModal`'s buttons land for one, two and four lines, `ListView`'s scrolling and wrapping,
`Rect`'s anchoring, and that every widget's hit-test agrees with where it draws. Appearance is
checked by the captures of section 4, which can't be committed.

---

## 17. Open questions

- Which retail screen is first for the Pages composite of section 11 to be proven on? (The Tracker's
  was the journal's chest tracker, the Catalogue's the Georama request list.)

---

## 18. The control tree (`dc::ui::node`)

The framework's screens are moving onto a tree of controls modelled on Godot's: every piece of a screen
is a control with a place, a look and children, laid out by containers, coloured and lettered by a
theme, taking the pad and the mouse itself, and drawn through a canvas that alone knows how the game
draws. A screen says what goes where; it doesn't call the game's drawing, load texture blocks or set
the bilinear switch. The aim is a UI that modders can add dialogs, menus and HUD elements to, and
whose looks a pack can change, without the PS2's drawing model in the screens. It's in
`port/src/ui/node/`, tested in `port/src/tests/ui_node_test.cpp` with a canvas that records and a font
of fixed widths.

```text
port/src/ui/node/
    types.hpp          Vec2, Rect2, Color, Margins, size flags, mouse filter, focus mode
    signal.hpp         Signal<Args...>: callbacks connected, disconnected (also while emitting), emitted
    canvas.hpp         Canvas, TextureRef, Font, TextLine, Lettering, HAlign, TextureFilter
    theme.hpp          Theme, StyleBox (Empty, Flat, Texture: a nine-patch)
    control.hpp        Control, Anchors, LayoutPreset, Action, InputEvent
    root.hpp           Root: layout, drawing, input, focus, hover, sounds
    containers.hpp     Container, HBox/VBoxContainer, MarginContainer, CenterContainer, PanelContainer, GridContainer
    widgets.hpp        ColorRect, Panel, TextureRect, NinePatchRect, Label, BaseButton, Button, ProgressBar,
                       ScrollContainer, ItemList, TextBlock
    render_canvas.hpp  RenderCanvas, MenuPicture, OwnPicture: the canvas on the game's 2D drawing
    game_font.hpp      GameFont: the game's fonts
    game_root.hpp      GameRoot: a tree run by the game's pad, menu pointer and sounds
    scene_document.hpp ui_scene and ui_theme documents: LoadUiDocuments, FindScene, BuildScene, SceneActions, HudScenes
    screen_values.hpp  ScreenValues, SceneBinds: the values a screen publishes and the binds kept to them
    game_screen.hpp    GameScreen: one of the game's screens from its game: document
    hud_layer.hpp      DrawHud: packs' HUD scenes over play
    retail.hpp         RetailTheme, PortScreenTheme, AddGameLabel and retail's looks: RetailWindowBox, RetailStayFrame,
                       PlateButton, MenuHand, StoneBanner, RetailDivider, TallyCounter, ItemLabel, RetailProgressBar,
                       RetailBrackets, RetailScrollBar, RetailTabPlate, RetailList
```

### Controls

A control's rectangle is its anchors in its parent's (shares of it) moved by its offsets (pixels),
grown to its minimum size (from the edge its anchors hold it at, or as `grow_horizontal` and
`grow_vertical` say: a label standing on a point grows back from it to be right-aligned there, both
ways to be centred); `SetPlace` and `SetAnchorsPreset` are the usual ways to set them. A
container places its children itself, by their minimum sizes, size flags (fill, expand, shrink to the
start, middle or end) and stretch ratios. A control draws itself, then its children in order, each
over the last, under its own and its parents' `modulate`, then `DrawOver` over them (a list's hand
and scroll bar over its rows); `clip_contents` clips its children to it,
and `texture_filter` says how its pictures are sampled (inherited, nearest at the top). `Process` is
called once a game tick for animation. A control's `draw` signal (Godot's) lets a screen draw something
of its own in the control's place in the order, such as one of retail's windows that has no control.

A control that goes away from one of its own signals (a menu closed by its button) or from `Process` is
`QueueFree`d: it leaves the drawing, the mouse and focus at once, and is freed when the root has finished
the call it's in (input, a tick, laying out or a focus change; at the end of the next such call when
queued outside one), as Godot's `queue_free` does, so a screen keeps no pointer to it past that. The root lets go of focus, hover and the mouse's
capture of anything taken out of the tree, and stops handing an event on when a control it reached left.

### Themes

A control's colours, constants, fonts, font sizes, style boxes and sounds are looked up by its theme
type ("Label", "Button") and a name: in its own overrides, then in each theme up the tree, then in the
default theme, under its `theme_type_variation` before its own type. A theme falls back to another, so a
pack's theme can change single entries over the retail theme. A style box draws a control's surface and
says how far in its content sits.

### Widgets

Labels wrap at spaces when `autowrap` is on and reshape their text only when the text, font, size,
lettering or width changes (`TextBlock`). Buttons press on Accept while focused, or on a click let go
over them, and draw their theme's box for their state. An `ItemList` moves its choice with Up and Down
(and to the row the pointer moves over), scrolls to keep it in view, picks it with Accept or a click
(on the press, as retail's menus take the pad's), and lets a press past its ends go on to move focus. A `ScrollContainer` scrolls its child by the wheel or its bar, and to the focused control
under it.

### Drawing

`RenderCanvas` draws on the game's 2D path in the logical 640x480 frame. A retail picture
(`MenuPicture`, by its name in the texture manager) is found and its block made resident as it's drawn,
and drawn at whole pixels through `DrawMenu2DSprite` (its alpha-only form for a picture drawn as painted, as
the framework's `Picture` drew them, its coloured form for a tinted one), so the port's swaps for retail's sprites (a
controller's glyphs, translated painted titles) still apply; the port's own pictures (`OwnPicture`) and
fills go straight to `draw2d`. Its clip is `draw2d::SetClip`, which `draw2d::State()` and
`SpriteState()` add to the states they give: sprites, the game's text and captions. (Draws that read
mglib's state directly, the 3D sprites and effects, aren't clipped; none draws in a tree.) A canvas made
while another's clip is set draws within it and puts it back. A port picture about to be destroyed is
`ForgetOwnPicture`d, so an old reference to it draws nothing. A picture's colour is the GS's: 1 leaves it as painted, up to 2
brightens it, and a retail picture's alpha goes past 1 (0x80) where retail drew one so, as the GS takes it; a fill's colour is the
colour drawn. `DrawTextureShaded` draws a picture with a colour at each corner (`Corners`), as
retail's corner-coloured sprites are drawn (the save boards fading at the screen's edges, the item board's cells darkening across),
through that same sprite call, which none of the port's swaps takes, its two triangles meeting along the rising diagonal or, where `Corners::diagonal` says, the falling one (as some of a speech bubble's pieces); a `TextureRect`'s `shade` draws it so. A `TextureRect`'s `flip_h` and `flip_v` read its region backwards, as retail's negative widths and heights do. `DrawQuads` (a `QuadBatch`) draws quads a screen laid out itself, four corners each, from one picture in one batch: the message windows' text (`AddLaidQuads` takes quads made for the 2D layer, the letters' and the button symbols', with their picture's binding). `DrawTextureAs`
(a `TextureRect`'s `sprite_call`) draws through the sprite call retail used where the colour doesn't choose it, as retail drew some
menus' pictures: the menus' coloured call even untinted (its swaps and row cut differ from the untinted call's), or the plain call,
which the menus' swaps (`DrawMenu2DSprite`'s) don't take and which doesn't cut a source a row or two taller than its rectangle. `GamePicture` names a picture by
the texture the game holds it in (an item's icon sheet, a pack's icon), for a tree built for one draw. `DrawRectShaded` (a
`DrawTextureTurned` (a `TextureRect`'s
`turn`) turns a retail picture about a point through one of retail's turned sprites, the menus', the Georama editor's or the town's event pictures' (coloured), with their
quirks (other pictures, and a retail picture at a rectangle that isn't whole, draw upright). `DrawRectShaded` (a `ColorRect`'s `shade`) fills a rectangle with a colour at each corner, as retail's gradient bars are drawn (`DrawMenuColorGradation`). `DrawRectBox`
(a `ColorRect` that's a `box`) fills as retail's fill box fills (`MGFillBox`), at whole pixels and rows (a row half a field row). A picture is sampled by the canvas's filter (each control's `texture_filter`, nearest unless it says otherwise). A tree drawn where
retail drew straight away (`DrawMenuTree`, `ScopedMenuTree`) takes retail's bilinear switch as it's set (`RetailFilter`), so its
sprites sample as retail's did.

### Text

A `Font` shapes a line at a size (a multiple of the font's own) and a `Lettering` (its colour and the
game's effects: shadow, outline, bevel, engraving, painted lettering, halo, letter spacing, kerning,
stretch) into a `TextLine`, which is measured and drawn at a point with an alignment. `GameFont` is the
game's fonts, drawn as the framework's `Label` draws them: the game's own text renderer for a line at its
own size, weight and colour (a lettering colour exactly one of the palette's, `GameTextColor`), the
scaled renderer for every other, both on the canvas the line is drawn on: the scaled renderer's quads go to it
(`caption::ScopedQuadSink`, drawn by `Canvas::DrawQuads`) and the game's text, whose message windows draw as retail's trees, draws them
on it (`ScopedTreeCanvas`); `detail::TextOn` sets both for a while, as the retail looks do for their words. It lays out a text's own line breaks as the game does (`Font::BreaksLines`),
so a label that doesn't wrap hands it the whole text. `LaidOnceFont` lays each text out once and draws that line after, for a tree
built anew each draw over text retail kept laid out (a static `GameText`), so the game's random numbers are drawn on once, as retail
drew on them. No new font is drawn: where the game has no font for something (its
sprite digits, its painted headings), the picture stays.

### Running a tree

`GameRoot` holds a tree for a screen the port runs: each tick the pad's new presses go in as actions
(`GamePad.Down`, without repeats while held, as the framework's lists read the pad),
the menu pointer's motion, clicks (the right button as Cancel) and wheel as mouse input, then the tree
moves on and is laid out. Theme sounds named `menu_cursor`, `menu_confirm` and `menu_refuse` play as the
menus' sounds. A mouse button's release goes to the control its press went to; a wheel step a control
doesn't use goes on to the list or scroll container it's in.

### The retail theme

`RetailTheme` letters text in the game's font and white, plays the menus' sounds, and frames a focused
plate button with retail's selection frame. Retail's looks that are more than a picture draw on the canvas
they're given, through the framework's retail drawing's canvas forms (each of `TrackerWindow`, `HelpBox`, `TabPlate`, `Divider`,
`ItemIcon`, `Cursor`, `Brackets`, `ScrollBar`, `ProgressBar`, `BevelButton` and `ListView` takes a canvas; its older form draws on one of
its own, sampled as the game's bilinear switch is set). Those that sampled their pictures nearest whatever they were drawn in still do; the others, which took the switch as it was, sample as their control's filter says (nearest unless it says otherwise);
their words and titles are drawn on the canvas too: `RetailWindowBox` (a `WindowPreset`),
`RetailStayFrame`, `PlateButton` (`BevelButton`), `MenuHand` (`Cursor`, following focus, a given control
or a spot, and the mouse's pointer where it takes it), `RetailTabPlate` (`TabPlate`), `StoneBanner` (at a brightness, with its title's style), `RetailScrollBar` (`ScrollBar`, its
state the screen's), `RetailDivider`, `TallyCounter` (`DrawCounter`'s "[done/total]"), `ItemLabel` (an
item's icon and a line after it, which stands at the left edge where there's no icon to draw: whether there
is is known only once the icon is drawn), `RetailProgressBar`, `RetailBrackets`, `RetailList` (`ListView`
with the rows as its children, read by the pad and the menu pointer as `ListView` reads them) and `CaptionTitle` (a title in the
menu captions' lettering over a painted one, `caption::DrawTitle`, the painted picture where that font is missing). `SpriteNumber`
is a number in one of retail's sprite digit sets (`DrawMenuNumber`): right to left from its right edge, each digit a row short of its
cell, cut at its clip as `MenuTextureClip` cuts a sprite. A screen built
on them looks as it did before it moved, pixel for pixel. `AddGameLabel` stands a label in the game's font
on a point, as the framework's `Label` draws at one.

`PortScreenTheme` is the retail theme for the port's own screens (the catalogues, the trackers): text
the tree draws on the game's text renderer is laid out without drawing on the game's random numbers, which
it did before they moved, every frame (the scaled renderer never draws on them). The banner's title and the
progress bar's words are still the framework's `Label`s until those looks move.

### Scenes from packs

A pack describes a screen of its own in a **`ui_scene`** document (`gameplay/ui/scenes/<id>.json`, the ID with
`:` as `.`), and looks over the game's in a **`ui_theme`** document (`gameplay/ui/themes/<id>.json`), both read
at start-up after the quests from the data and every active pack, one ID a file, the highest-priority pack's
first, a file named for its ID (`port/src/ui/node/scene_document.cpp`); JSON Schemas are in `tools/datapacks/schema/`. A scene is built
once as it's read, so one that can't be is reported in the mod report then, naming where.

```json
{
  "schema_version": 2, "kind": "ui_scene", "id": "pack:board", "theme": "pack:dark",
  "text": { "title": "Notice Board", "take": "TAKE IT", "leave": "LEAVE" },
  "root": {
    "type": "panel", "preset": "center", "size": [360, 180],
    "looks": { "styles": { "panel": { "retail_window": "blue_stone" } } },
    "children": [
      { "type": "label", "text": "title", "position": [24, 16] },
      { "type": "vbox", "position": [132, 100], "size": [96, 60], "children": [
        { "type": "plate_button", "text": "take", "focus": true, "focused": true,
          "on_pressed": [{ "quest_stage": { "quest": "pack:notice", "stage": "taken" } }, "close"] },
        { "type": "plate_button", "text": "leave", "focus": true, "on_pressed": "close" } ] },
      { "type": "menu_hand", "hand_offset": [-34, 3] } ]
  }
}
```

- **Controls:** `control`, `panel`, `color_rect`, `label`, `texture_rect`, `tile_map`, `nine_patch`, `button`, `plate_button`,
  `progress_bar`, `item_list`, the containers `vbox`, `hbox`, `margin`, `center`, `panel_container`, `grid`,
  `scroll`, and retail's `stone_banner`, `caption_title`, `divider` and `menu_hand`. Each has a `name` (for a path to it), a place
  (`preset` with a `size` and an `offset`, or `position` and `size`, or `anchors` and `offsets`; `min_size`,
  `size_flags`, `stretch_ratio`, `grow`), `visible`, `modulate`, `theme_type` (a variation), `clip`, `filter`,
  `mouse`, `focus` (takes focus) and `focused` (has it as the scene opens), its own `looks`, its type's properties
  and its `children`.
- **Text** is named: `"text": "title"` is the document's `title`, whose key is `ui.<id>.<name>` for the language files, the ID's
  `:` as `.` (`ui.pack.board.title`). A label's, button's or banner's `args` fill its text's `%1`, `%2`... and are read again each
  tick: `{"quest_stage": id}`, `{"quest_var": {"quest", "var"}}`, `"money"`, `{"item_count": item_id}` (what the party carries),
  `{"game_number": slot}`.
- **Pictures** are retail's by their name in the texture manager, `"retail:gaiji"`, or a pack's PNG or KTX2 by its path in the
  packs, `"ui/board.png"` (the highest-priority pack's file), up to 4096 pixels a side. A pack's picture is read as the document
  is and is as many logical pixels as it has pixels: draw one at more detail at a smaller size with a texture_rect's `expand` and
  `stretch`, and `"filter": "linear"`.
- **Looks** (`looks` on a control, or a theme's `types`) are by theme type: `colors` (a text colour's name or
  [r, g, b(, a)] from 0 to 255), `constants`, `font_sizes`, `fonts` (`thin`, `normal`, `bold`, `status`, `title`),
  `sounds`, and `styles`: `flat` (a colour and a border), `retail_window` (`blue_stone`, `paper`, `dark`,
  `recessed`), `picture` (a region as a nine-patch) or `empty`, each with `margins`. A theme falls back to the
  port's screens' theme for anything it doesn't set.
- **Actions,** a button's `on_pressed` and a list row's `on_activated`, one or a list run in order: `"close"`,
  `{"open_scene": id}`, `{"quest_stage": {"quest", "stage"}}`, `{"set_flag": n}`, `{"clear_flag": n}`,
  `{"play_sound": name}`. They are fixed until Luau, which connects to the same signals (`pressed`,
  `item_activated`).

A quest shows a scene with its `show_scene` step (docs/QUEST_FRAMEWORK.md), in the conversation's place: the NPC
host runs it with the pad and the mouse until it closes, then the quest's `then` steps run and the conversation
goes on (docs/DIALOG_FRAMEWORK.md, "A scene in the window's place").

A scene with a **`hud`** field shows over play and takes no input (`port/src/ui/node/hud_layer.cpp`): `where`, `town`
(while the player walks, over the town's clock and names) and `dungeon` (over the floor's status, while it shows),
both if left out; `when`, `{"quest": id, "stages": [...]}`, while the quest is at one of them, always if left out. Each
keeps to the window's edge its place is nearest, as the dungeon's status does: a scene whose middle is in the logical
frame's left, right, top or bottom third moves with that edge on a wider window. The town's clock sits at the top
right and the dungeon's status at the top left and bottom left.

```json
{ "schema_version": 2, "kind": "ui_scene", "id": "pack:tracker",
  "hud": { "where": ["town", "dungeon"], "when": { "quest": "pack:notice", "stages": ["taken"] } },
  "text": { "line": "Rats left: %1" },
  "root": { "type": "panel_container", "preset": "top_right", "size": [150, 30], "offset": [-12, 80],
            "looks": { "styles": { "panel": { "retail_window": "dark", "margins": [12, 6, 12, 6] } } },
            "children": [ { "type": "label", "text": "line", "args": [{ "quest_var": { "quest": "pack:notice", "var": "rats" } }] } ] } }
```

A scene with a **`journal`** field, `{"label": "tab"}`, is a page of the Journal (the battle menu's and the Georama menu's):
it's listed after the game's own pages under its label (a text of the document's), the packs' pages by ID; the category window shows
eleven rows, the game's seven and four packs', and scrolls past them, with a scroll bar (`port/src/game/menu_manual.cpp`). Chosen, it runs
with the pad and the mouse (`ui::JournalPointer`, which works the whole Journal for both menus' pointers), until Cancel that nothing on it
takes, or its `close` action, goes back to the list. A scene is a HUD or a journal page, not both.

### The game's screens

The game's own screens are scene documents too, `game:<screen>` (`port/gameplay/ui/scenes/game.<screen>.json`), in the
format packs use, each held by a `ui::node::GameScreen` (`port/src/ui/node/game_screen.hpp`): built once into a control
tree that stays, every piece named, so whatever reaches a screen (Luau, a later theme) finds its pieces by path
(`money_board/amount`). The game's code decides what a screen shows and publishes it as named **values**
(`ui::node::ScreenValues`) each time it draws; the document decides how, and where each piece stands. They are read from
the copy shipped beside the game (`assets/gameplay`), which always matches the code publishing their values, or else the
data's; never from a pack, which is reported: what a pack may change on them waits for the enhanced theme. Drawn where
retail drew them, by `game::DrawGameScreen`, or at their place in a tree retail's drawing still builds, by
`game::AddGameScreen`. So far: the money board (`game:money_board`, the item menu's, shops' and storage's), the trash can
(`game:trash_can`, those screens' and the weapon menu's), an item's icon (`game:item_icon`) with an attachment's number or the weapon in a
Synthesis Sphere over it (`game:item_mark`), the item and weapon menus' page arrows (`game:page_arrows`), the item menu's active
items (`game:active_items`), three slots each with an icon in it, and the item board's frame, cells, scroll bar, count
and tabs (`game:board_cells`, `game:board_frame`, `game:board_scroll_bar`, `game:board_count`, `game:board_tabs`, the Georama parts'
`game:village_tabs`), each from the sheet its screen gives it, with its marks on a weapon equipped and on an empty cell
the active items take up (`game:mark_equipped`, `game:mark_reserved`). Its icons stand in a grid of their own, only the rows in
view (`game:board_icons`). The item menu's board, and the one the weapon menu, shops and storage show of what the party
carries, is one scene of these with the item tabs (`game:item_board`); the shops' own boards are scenes of the same parts (`game:shop_board`, `game:storage_board`). The status panels share two more: how much is left of
how much (`game:now_and_max`), and a member's status, an ailment or stamina (`game:status_badge`); the item menu's panel of a
party member (`game:member_panel`) holds both, its gauges as long as the member's most, with steps for the member's model
and name. The menus' cursor: the bobbing hand in its three poses (`game:cursor_hand`), the orange frame closing in, small
or large (`game:cursor_frame`), the item the hand holds, with its number or weapon (`game:held_item`), and the item menu's
arrows to where that may go (`game:item_targets`). Some screens still draw a hand of their own: the title, the save and
load lists, Register Name, the floor select, a message's choices (each a piece of its own scene), and the port's Options,
manual, quest tracker and confirm dialogs. The menus' help window (`game:help_window`) and a message window's frame (`game:message_frame`),
each nine pieces stretched by anchors to the size its screen gives, their text still the game's; and what a full bag makes
the party throw away (`game:overflow_slots`), a glowing slot for each with its icon, with a step for the message. A
weapon's holes and what's fitted in them (`game:weapon_sockets`, the weapon menu's too), the YES and NO plates
(`game:yes_no`), and the item menu's question before Powerup Powder is used on a weapon
(`game:powerup_question`), made of those two, the cursor's frame and hand, and a step for its message. The dimmed picture
of the game behind most menus, which also fades some in and out (`game:frame_picture`; the battle menu's ring and the weapon
list have `game:menu_backdrop`, the Atla board its fades), and the fill over the whole screen (`game:screen_fill`).

The weapon menu shows each weapon as a card (`game:weapon_card`): its shadow and its model, at a step, its WHp and Abs
(`game:weapon_gauges`), element and four values (`game:weapon_values`), the plate its name goes on, its stars
(`game:weapon_stars`) and abilities (`game:weapon_options`), its sockets, or an empty place's mark (`game:weapon_empty`);
and, while it's being fitted, its board (`game:weapon_board`), whose three pages (`game:weapon_page_status`, `_element`,
`_monster`) name each stat's row, with its gauge, its number, red where a build-up would raise it, and the mark of one at
its most. The whole menu is one scene (`game:weapon_menu`): the members' faces, the cards, how many powders there are
(`game:powder_counts`), the action plates (`game:weapon_actions`), its questions and warning, each a box as wide as its
words (`game:weapon_prompt`, `game:weapon_warning`), what a weapon may be built up to (`game:build_up_list`), the board
alone for choosing an attribute and for a build-up's preview, and the item board for fitting. Its cursor and mouse ask it
for places as the item menu's do, but for a click in the list, which goes by strips of the screen; where a card settles and
the line the weapons' names stand on are the code's.

The Allies page is one scene too (`game:allies`): the ring, blended as retail blended it by a step either side, each member's
face with their small gauges (`game:ally_gauges`), the panel of the one in front (`game:ally_panel`: name, defence, weapon
and status, and their HP, WHp and water, `game:ally_status`), and the cursor. The faces turn about a
place in the scene (`turntable`), and the cursor's frame and hand and the mouse ask it for theirs; how wide the ring turns
is the code's, so its picture and the faces are moved together.

So is the Georama parts' page (`game:georama_parts`): the list of a village's parts, each one's plate with its picture, its
gauge and how many are built (`game:georama_part`, `game:build_count`, the town's too) and its six slots (`game:georama_chip`:
what each waits for, its hole, the element in it), or an empty place (`game:georama_empty`); the board of elements
(`game:georama_board`, `game:element_icon`) with the villages' tabs; the picture of the game behind the menu over the list's
ends (`game:georama_fade`); and the element in hand, the cursor and its frame. The list's chosen part eases to `list`, and
the cursor and the mouse find its slots by places beside it there. The parts' names and the page's warning are the game's
messages, at steps, and the completion's flash is blended as retail blended it, as the Allies' ring is.

The item shop and the storage are a scene each (`game:item_shop`, `game:storage`): the player's board, trash can and money, the
shop's goods with a ticket on each (`game:shop_tickets`) and the price of the one under the cursor (`game:price_tag`), or the
storage's own board; what the deal comes to (`game:shop_balance`); an icon flying from one board to the other, which takes
off and lands at places of the scene's; the cursor with what it holds; and the help window. The picture of the game behind
them, the keeper's model, and the messages are drawn at steps, the keeper's bubble and the fade after the scene.

So are the fishing exchange and records (`game:fish_exchange`, `game:fish_records`): a list of five rows with its bar, the
exchange's help, points and question, and the hand, with the rows and the question's plates the mouse finds.

The save and load screens are one scene (`game:save_menu`): the list of slots, each a board of its save (`game:save_board`) or
an empty one (`game:save_new`), whose pieces fade by their rows as they near the screen's ends; the hand; and the load screen's
title. Its list stands where the chosen board settles, and the mouse finds a board by the list's `area`.

The Register Name screen is one scene (`game:name_entry`): the face and title, the name with the frame round its next letter
(`game:name_frame`), the keyboard with its tabs, the cursor's frame and hand, and the windows of what it asks or says. Which
keys a keyboard has and where each stands from the first is the code's, by language, as is where the cursor goes and what the
mouse finds on them; all of it follows the scene's `keyboard` and `name` where those are moved whole.

The dungeon's quick character change (`game:quick_change`) and the port's element picker (`game:element_picker`) turn their
rings about a place of their scenes' (`ring`), with their cursors' beside it (`ring_cursor`, `ring_hand`, as they stand once
it's open); Stand-in Powder's plate (`game:stand_in_powder`) shows the money and the powders left.

What lies over the world map is a scene (`game:world_map`): a mark on each place reached, the hand, the window of the place it's
on, and the question; the map itself is the renderer's, and the marks and the hand go by where its places project to. The
Escape Powder's plate stands beside the dungeon's question of leaving (`game:escape_powder`), and the weapon menu's scene has
a weapon's abilities listed beside its card (`game:weapon_abilities`).

The event item board (fishing's bait, the rods, an event's items) is a scene (`game:event_items`): its rows of slots and the
items in them, cut to the board's window, and its frame, wider and taller in the languages with longer words. An event says
where the board stands; the cursor, the mouse's slots and the words go by its places on it.

The dungeon's HUD is a scene (`game:dungeon_hud`), which slides in from above: HP's gauge and the weapon's (`game:hud_gauge`:
a frame as long as there is of it, what's left in the colour that calls for, the experience under a weapon's, and their
numbers, `game:hud_number`), thirst, the active items, the floor and what's found on it, and the weapon at the bottom left; with an
ailment's name under it (`game:hud_ailments`). The weapon's gauge of how charged it is stands beside that (`game:weapon_gauge`).

The minimap is one scene (`game:minimap`) the floor, the monsters and the items each give their values of: its cells, a `tile_map`
of the parts found (and, with a map, of those that aren't, darker), the player's arrow, and the traps, boxes, Atla, monsters
and items that show. What stands where something in the world projects to is placed there by the code: the lock-on's four corners
(`game:lock_on`), the target's life (`game:enemy_gauge`) and each hit's number as it hops (`game:hit_value`, its digits in the colour
of what was hit). The card that names a floor as it begins (`game:floor_card`) and PAUSE (`game:pause`) are scenes too.

The town's clock (`game:town_clock`), the banner of a new day (`game:day_banner`, its words cut from each language's picture and the
line under them as long as they are), PAUSE over its shade (`game:town_pause`) and Georama mode's cursor, plate and stock
(`game:map_cursor`, `game:part_plate`, `game:part_stock`) are scenes; the Georama menu's analysis is four, drawn between the
menu's own pieces: its moving back (`game:analysis_back`), the bars (`game:analysis_bars`), the line at their feet
(`game:analysis_line`) and the headings (`game:analysis_headings`, which the mouse asks for the third's place). An event's
pictures each draw through one (`game:event_picture`), upright or turned; its prompts to press are one more (`game:event_battle`).
The floor select's board is one scene (`game:floor_select`): the floors' rows in view, each slab cut to the board, with its name,
number and Atla, their counts, the frame with its bar and the dungeon's name, and the corners and hand on the chosen floor.
The list slides in the code, which asks the scene where the list, the choice and a limited floor's mark stand; the mouse asks
it too. The screen that asks for a language is `game:language_select`, a band a language.
A fade, an event's filter and a cut to black are all the menus' fill over the whole screen (`game:screen_fill`).

A message window's own pieces are scenes drawn around its text: the frame, the speech bubble (`game:speech_bubble`, whose picture the
game makes anew as the bubble is shaped, shaded from its middle out) and the marks over the words (`game:message_marks`). The text
itself is the game's text renderer's, laid out by it and drawn on the framework's canvas.

The menus stand over the town or floor darkened (`game:menu_backdrop`). The battle menu's ring (`game:menu_ring`) and the Georama
menu (`game:georama_menu`) are each a scene of their icons (`game:menu_icon`, the words the painted ones or the port's lettering),
the frame and the hand on the chosen one, and the places where the icons rest, which the code slides them to and from and the
mouse asks for. The manual's pictures lie side by side and slide
(`game:manual_pages`). The title, the attract, the opening and the boot's warnings are small scenes drawn between the 3D they stand
in: what fades is given its alpha, what flies its place.

The item menu is one scene of all of these (`game:item_menu`): the menu's document places each part, in the order they're
drawn, and a value shows it or not (`has_overflow`, `is_asking`, `has_cursor`). The game's code keeps the pad: what a press does and which
item is selected. Where things are, it asks the scene (`GameScreen::PlaceOf`): what it works out from a part's place, such as
the rows of a scrolling board; what the cursor frames and the mouse points at, which the documents hold as plain controls
beside the pieces (`cursor`, `cell_area`, `yes_cursor`); where a message's text starts and what the member's model is cut to
(a `game_draw`'s own place); and the slot an icon flies to. So all of these follow a part that's moved. The member's model
itself stands where the camera puts it, only cut to its place, and the arrows to where an item may go (`game:item_targets`)
hold places of their own on the screen. What's still drawn by the game at steps in it: the
member's model and name, the messages, the fade (a scene of its own, with the state its picture needs) and the debug
build's item list.

What their documents add to the format (a pack's scene may use it too, but nothing publishes values to packs' scenes yet: there
a `bind` keeps what the document gives, and a `repeat` shows all its `max`):

- **`bind`** keeps a control's properties to values by name: `visible`, `position`, `rect`, `width`, `alpha` (0 to 1),
  `modulate`, `draw` (the game's own drawing at the control's place: a 3D model, a message window not yet a document);
  `region`, `picture`, `frame`, `rows`, `flip_h`, `flip_v`, `fade` (how much shows along its top edge and its bottom one, 0 to 1; not with
  a `shade`, a `turn` or a `call`), `angle` and `pivot` (of one with a `turn`) on a texture_rect; `tiles` on a tile_map; `number`, `picture`, `frame` and `rows` on a sprite_number; `color` on a color_rect, `left` and
  `right` (its sides' colours) on one with a `shade`; `text` on a
  label without `args`, a plate_button, a stone_banner or a caption_title; `brightness` on a plate_button or a stone_banner, `lit` on a plate_button. A bound `picture` needs none in the document.
  A property with no value keeps what the document gives it. A control whose place is bound is placed by `position`, not
  by a preset or anchors; `alpha` and `modulate`, `position` and `rect`, or `width` and `rect`, aren't bound together. A
  gauge binds its `width` and anchors its pieces to it (a bar by `full_rect`, its end by `"anchors": [1, 0, 1, 0]`).
- **`repeat`**, `{"over": "slots", "max": 3, "step": [64, 0]}`, builds a control `max` times, each `step` from the one
  before, the i-th's values under `slots.<i>.` and as many shown as the value `slots` says. Found by the list, the index
  and the control's own name (`slots/2/slot`).
- **`"type": "scene"`** places another scene as a part, its values under the node's `values` name (`"values": "money"`:
  the part's `amount` is `money.amount`); a part's controls are under the node's name, in the part's own theme where it
  has one. It's laid out in the node's `size` (given with a `position` or a `preset`), so one that fills its parent needs both.
- **`sprite_number`**: a number in one of retail's digit sets (`picture`, `digits`: the 0's region, `overlap`, `rows`
  drawn between), its last digit ending at its position, as `DrawMenuNumber`.
- **`frame_step`** and **`frame`** on a texture_rect: a strip of pictures, the region moved `frame` times `frame_step`
  texels; on a sprite_number, another set of digits. **`rows`** there, `[top, bottom]`, cuts it to those rows of the screen, as retail cuts a scrolling board's.
- **`shade`** on a texture_rect or color_rect, `[left, right]`, `{"top": ..., "bottom": ...}` or its four corners, `[top left,
  top right, bottom left, bottom right]`: the colours it shades between; `{"corners": [...], "diagonal": "falling"}` has a picture's two
  triangles meet from top left to bottom right rather than rising. A picture's red, green and blue
  go past 255, to 510, to brighten it, as retail's do; a fill or a text under such a `modulate` stops at full.
- **`"stretch": "tile"`** on a texture_rect: its region again and again at its own size, from the top left, the last of each row and
  column cut at its edges (a gauge's frame, with its `width` bound); a region at least 4 texels each way and no more than 60,000 tiles (stretched past that), and not with a `shade`, a `fade`, a `turn` or a `flip`.
- **`turn`** on a texture_rect, `{"pivot": [7, 7], "angle": 0, "call": "menu"}`: turned about a point from its top left by an
  angle in radians, through one of retail's turned sprites (the `menu`s', as painted and opaque, the `georama` editor's or an
  `event`'s pictures'); not with a `shade` or a `call` of its own. Only retail's pictures turn.
- **`tile_map`**: a grid of tiles out of one picture, whose `region` is the first, the rest after it in rows of `sheet_columns`,
  drawn as big as `cell`. Which stands in each cell, and its colour, is the screen's value bound as `tiles`: with none it's empty, as a pack's is until packs' scenes get values.
- **`thin`**, **`brightness`** and **`lit`** on a plate_button: lettered as the menus' narrow painted plates, how bright
  (1 as painted; a stone_banner's too), and lit from below; **`title_color`** and **`title_scale`** on a stone_banner.
- A **`text`** may name a key the game has words for already, `{"key": "battlemenu.quit.yes", "text": "YES"}`, and a scene's
  **`theme`** may be `retail`, the look of the game's own menus, or `retail_once`, the same with each label's text laid out once for the run,
  for texts that don't change (every different one is kept).
- **`caption_title`**: a title in the menu captions' lettering over a painted one (`picture`, `region`), its letters stretched over
  `letters`, `[left, top, right, bottom]` of the painted picture, `space` between them; the painted one is drawn where that font isn't there.
- **`box`** on a color_rect: filled through retail's fill box, at whole pixels, as its menus' fades are.
- **`game_draw`**: a place for the game's own drawing, bound by `draw`.
- **`call`** on a texture_rect or sprite_number, `menu`, `menu_coloured` or `plain`: which of retail's sprite calls draws
  it, as retail drew that picture; **`flip`**, `["h"]`, `["v"]`, mirrors a texture_rect.

### Screens on it

| Screen | Unit | Compared |
|---|---|---|
| `ConfirmModal` (the battle menu's Quit, the world map's and the floor select's leave questions, the title's Exit) | `port/src/ui/framework/dialogs.cpp` | The harness's `menu_quit`, two builds, pixel for pixel |
| `Catalogue` (the Georama request list, the bestiary, the journal's fish page) | `port/src/ui/framework/catalogue.cpp` | Opening, moving, a page turned and scrolling, two builds, pixel for pixel |
| `Tracker` (the journal's chest tracker) | `port/src/ui/framework/tracker.cpp` | Opening, moving, the filter turned and wrapping, two builds, pixel for pixel |
| The title menu's rows and the version line (type variations `TitleRow` and `TitleVersion`) | `port/src/title/title_menu.cpp` | The rows fading in and settled, two builds, pixel for pixel; the version shows only in a release build |
| The floor select (`game:floor_select`: the slabs, the floors' names and numbers, the Atla and the counts, the frame, the bar, the dungeon's name, the corners and the hand); a limited floor's mark, the dungeon's name where its plate is blank and the message stay the game's drawing | `port/src/game/menu_dungeon.cpp` (`SetFloorSelect`) | Every dungeon's as it opens, the Divine Beast Cave's and the Demon Shaft's with every floor walked through, paged and left, and three others' in part, two builds, pixel for pixel; every dungeon's, its list sliding, in six languages, is compared in a test |
| The language select (`game:language_select`: `lang_set`'s bands, the title's hand for the mouse) | `port/src/game/langset.cpp` | Fading in, settled, moved and wrapped, two builds, pixel for pixel |
| The journal's category window | `port/src/game/menu_manual.cpp` | Settled, the hand sliding, moved, and faded behind an open manual, two builds, pixel for pixel |
| `HelpBox::DrawTitled` (the battle menu's and the Georama menu's help) | `port/src/ui/framework/surfaces.cpp` | The ring fading in, settled and moved; the Georama menu, two builds, pixel for pixel |
| The Georama menu's Analysis page controls line | `port/src/game/editmenu.cpp` | The page opening and settled, two builds, pixel for pixel |
| The Options screen: its title and tab plates, the rows' scroll bar, EXIT, the help window (retail's message, by its draw signal), the text (tabs, rows, values and their arrows, the shortcuts, HDR calibration's words), the brackets and the hand | `port/src/options/draw.cpp`, `port/src/options/screen.cpp` | Fading in, moving, a value stepped, the next tab, opened from the title, two builds, pixel for pixel; calibration (HDR) wasn't reached |
| The save and load screens (the battle menu's, the Georama menu's, the title's and at start-up), one scene (`game:save_menu`): each slot's board (its picture, number or "Auto", name, play time, dungeon count, town and faces, each fading at the screen's edges as retail's did), the new file's board, the hand, the icon and LOAD; the message stays retail's window, by a draw signal | `port/src/game/menu_save.cpp` (`SetSaveBoard`, `SetNewFileBoard`), `port/src/game/memcard.cpp` (`DrawMenuSave`) | The battle menu's save list fading in, scrolled to both its ends, a file chosen, and left; the title's load list fading in, scrolled fast to the autosave, its question, two builds, pixel for pixel; the "!" of a save naming missing items and the after-ending save weren't reached |
| The shared item board (the item menu's, the weapon menu's, the shops' and storage's, and its parts the Georama parts' page and the shops draw): its cells, the icons over their shadows, attachments' numbers and spheres' weapons, the marks, the tabs, frame, scroll bar and counts; an item's icon wherever it's drawn (`DrawIconParts`); the Georama parts' board is `SetGeoramaBoard`, its elements `SetElementIcon` | `port/src/game/menu_draw.cpp` (`SetItemBoard`, `SetBoardIcons`, `AddIconParts`) | The item menu opening, its board's three pages, scrolled and moved; the weapon menu's board; the Georama page from the battle menu, two builds, pixel for pixel; the shops and storage were compared with their own screens |
| The item menu: its trash can, money board, page arrows, an item it must throw away, the icons flying to the active items, its active items and party member's panel (its plates, the active items' icons and counts, defence, the HP and weapon gauges with their bars and numbers, thirst, the ailment, the tabs and the weapon's icon and attack); the member's model, its motion and name stay the 3D renderer's and the game's message, by draw signals at their places. The pieces any menu moved this way is built of are in `port/include/game/menu_tree.hpp` (`AddMenuSprite`, `AddMenuNumber`, `AddMenuGradation`, `AddMenuReload`, `AddMenuDraw`, `AddIconParts`, `DrawMenuTree`) | `port/src/game/battlemenu.cpp` (`ItemMenuModeDraw`, `SetActiveItems`, `SetMemberPanel`, `SetOverflowSlots`, `SetItemTargets`, `SetPowerupQuestion`), `port/src/game/menu_draw.cpp` (`SetCommonTrush`, `SetCommonMoneyBoard`), `port/src/game/menuiconautoget.cpp` | The item menu opening and on its pages, the trash can chosen, the battle menu's ring and the allies page (which share the number helper), the dungeon's item menu and its HUD after, what a full bag makes the party throw away, on each page, two builds, pixel for pixel; low HP's colours and the icons flying in weren't reached; the question before an item dropped with the mouse is thrown away (`game:discard_question`, `port/src/ui/menu_mouse.cpp`) looks better than it did, its window as wide as its words, and was looked at in all five languages |
| The shops and storage, a scene each (`game:item_shop`, `game:storage`): the two boards, the shop's price tickets (small and the chosen one's), the running total, CHECK, the storage's counts, the page arrows, the shop's heading, an icon in flight, the cursor and what it holds, and the help window; the keeper's model and the messages stay retail's drawing | `port/src/game/shop.cpp` (`ItemShopDraw2`, `DrawChargeShop`, `SetShopTickets`, `SetPriceTag`, `SetShopBalance`), `port/src/game/menu_draw.cpp` (`SetGoodsBoard`) | Opening; buying and selling at once, with both questions; goods carried to the player's board and the player's to the shop; CHECK pressed; the pages, an icon put into the storage and out of it, and by hand; the trash can; leaving; two builds, pixel for pixel |
| The fishing exchange and records, a scene each (`game:fish_exchange`, `game:fish_records`): the board, its heading and bar, the prizes with their icons and prices or the ranks with their medals and sizes, the question's plates and the hand; the names, points, help and question stay the game's messages | `port/src/game/shop.cpp` (`SetFishExchange`, `SetFishRecords`) | Opened by `--town-menu 8` and `10`: each down to its end and back, a trade asked, left and refused, and closing, two builds, pixel for pixel; the board's mark for having landed a Mardan Garayan wasn't reached |
| The allies page, one scene (`game:allies`): the ring (blended as retail blended it, by draw steps either side), each member's face and gauges, the panel of the one in front (its plate, defence, HP and weapon gauges, thirst, name over its shadow, the weapon's icon and attack, the ailment) and the cursor; the message stays retail's drawing | `port/src/game/battlemenu.cpp` (`DrawCharaSelect`, `SetAllyGauges`, `SetAllyStatus`, `SetAllyPanel`) | Opening, settled, turning, an empty slot, back and a member chosen, and with a party of six every member's panel, turning between them and closing, two builds, pixel for pixel; an ailment's badge wasn't reached, nor can the message be, whose state nothing in the game sets |
| The Georama parts page (the battle menu's GEORAMA PARTS and the Georama menu's CONFIG/ASSEMBLY), one scene (`game:georama_parts`): each part's plate, gauge and counts, its picture, its elements with their sockets, links and the villagers' calls, the completed parts' sign and flash (blended as retail blended it), empty plates, the element board and the villages' tabs, the village arrows, the frame picture's fade and tint, and the element held under the hand; the names and the warning stay retail's drawing | `port/src/game/memcard.cpp` (`DrawMenuAtoraSelect`, `SetGeoramaPage`, `SetGeoramaPart`, `SetElementIcon`, `SetBuildCount`), `port/src/game/menu_draw.cpp` (`SetGeoramaBoard`) | Opening and closing, the parts scrolled, through every slot, two villages, the warning, and from the Georama menu an element taken, carried to the board and put down, two builds, pixel for pixel (the Georama menu's corner noise aside); the completed parts' sign and flash, the bobbing sign, an empty place and the town's count beside its bar weren't reached, and the game's parts never ask for a link to the slot above or a villager's call |
| The Register Name screen, one scene (`game:name_entry`): its plates and heading, the face, the name with its underlines and the frame and arrow over its slot, the keyboards (kana, alphabet with the accented rows, symbols) with their keys' shadows, the tabs and their flash, the hand and the help plates, through the menus' calls so the port's letters and the mouse's hand still take them; the title's window and the messages stay retail's drawing | `port/src/game/battle_globals.cpp` (`SetNameEntry`, `SetNameTop`, `SetNameKeyboard`, `NameKeys`) | Opened by `--town-menu 6`: fading in, its keys, letters typed, the symbols, the tabs pushed, PROFILE's message, the question, and accepted, in English, German and Spanish, two builds, pixel for pixel; the kana, which the PAL game can't show, weren't reached. Since it moved onto the canvas, REGISTER NAME's caption lettering differs from retail's call by one level at 13 edge pixels (not yet found) |
| The dungeon's quick character change (`game:quick_change`: the ring of faces, Stand-in Powder's plate and count) and its element picker (`game:element_picker`: the port's ring of element icons); the messages stay retail's drawing, the cursor placed by the message's step where there is one | `port/src/game/menu_dungeon.cpp` (`CharaChangeDraw`, `PickerDraw`, `SetStandInPowder`) | The ring opening, settled, turned both ways, taken and left, with three members and six; the picker opened, turned and taken; two builds, pixel for pixel; Stand-in Powder's question wasn't reached (its plate is compared in a test) |
| The weapon's status parts (the weapon menu's and the item menu's power-up question): WHp and Abs with their gauges and numbers, the At/Ed/Sp/Mp values, the status, element and monster tags with their bars, limits and the build-up's red numbers, the holes and the attachments in them | `port/src/game/battlemenu.cpp` (`SetWeaponGauges`, `SetWeaponValues`, `SetWeaponBoard`, `SetWeaponSockets`), `port/src/game/menu_misc.cpp` (`SetWeaponStars`, `SetWeaponOptions`), `port/src/battlemenu/weapon_menu.cpp` (`DrawWeaponCard`) | The weapon menu opening, a repair, the upgrade question, the build-up list, the warning, ATTRIBUTE's tags and CUSTOMIZE's holes and attachments, two builds, pixel for pixel; the build-up's gains in red and the monster tag weren't reached |
| The town's HUD: the day banner (`game:day_banner`), the clock (`game:town_clock`, in the window's top right; its hand turned by the Georama editor's turned sprite) and PAUSE over its shade (`game:town_pause`, the interiors' too), through retail's plain call, inside the anchor and layer retail drew them in. The weapon level-up's icons draw through `AddIconParts` already; its effect is 3D | `port/src/game/editloop.cpp` (`DrawDay`, `EdDrawClock`, `DrawSysGra`), `port/src/game/edit_in.cpp` | Walking in town at three hours, paused, and paused in an interior, two builds, pixel for pixel; the day banner is compared in a test, in every language and for days of one to four digits |
| The dungeon's HUD (`game:dungeon_hud`): HP and the weapon's gauges with their frames, fills and numbers (`game:hud_gauge`), thirst, the active items with their counts and glow, the keys and floor, the chosen item's frame and the weapon at the bottom left, through retail's plain call with its alphas taken as an unsigned char (as retail's call took them); and the ailments' names (`game:hud_ailments`) | `port/src/game/shot_freefuncs.cpp` (`topStatusInfo`, `SetHudGauge`, `BtStatusErrDraw`) | A floor's start with the HUD sliding in, the active items turned, hurt in a fight with experience gained, and paused, two builds, pixel for pixel; low HP and WHp, blinking, active items held, the last floor and the ailments are compared in a test |
| The dungeon's other pieces, each a scene: the weapon's gauge at the bottom left (`game:weapon_gauge`), PAUSE (`game:pause`), the minimap (`game:minimap`, its arrow turned by the menus' turned sprite), the enemy's life gauge (`game:enemy_gauge`) and the lock-on's corners (`game:lock_on`) where the target projects to | `port/src/game/dun/gameloop.cpp` (`SetWeaponGauge`, `DrawTargetLife`, `DrawtargetCursor`), `port/src/game/dungeonmap.cpp` (`SetMiniMap`), `port/src/game/monstorunit.cpp` and `port/src/game/randomitem.cpp` (`SetMapSymbols`) | A fight on the first floor: the gauge charging and spent, a monster locked on to, hit and followed as the camera turns, with its life, the map of the room found, and PAUSE, two builds, pixel for pixel; the map's other strengths, cells and symbols are compared in a test |
| The floor's title card (`game:floor_card`) and the damage numbers where a hit projects to (`game:hit_value`) | `port/src/game/collisiondata.cpp` (`StartMessageDraw`), `port/src/game/hitvalue.cpp` (`CHitValue::Draw`) | Five dungeons' floors as they begin, and a fight, two builds, pixel for pixel; every language, longer numbers, the other side's and the limited floor's lines, and money's and a miss's numbers are compared in a test |
| The event battles' button prompts, one scene (`game:event_battle`): the bar, CAUTION, the buttons sliding in at their scale, OK/COOL and the sparks, and the result | `port/src/game/ebattle.cpp` (`EBDraw`, `SetEventBattleButton`, `SetEventBattleOk`) | Not captured: no hook reaches an event battle; the buttons, OK/COOL and the sparks are compared in a test, the bar, CAUTION and the result reviewed against retail's calls |
| The menus' cursor: the bobbing hand (following the mouse's pointer where a screen has taken it) and the orange frame's corners, wherever retail's menus draw them (`DrawMenuObjectVibe`, `DrawObjectVibe`, `DrawMenuWaku` each draw a tree; `AddMenuObjectVibe`, `AddObjectVibe`, `AddMenuWaku` for trees of their own) | `port/src/game/memcard.cpp` | The battle menu's ring, the item menu, the weapon menu and CUSTOMIZE, the allies page, the Georama parts with an element held, the quick change and a shop, two builds, pixel for pixel |
| The weapon menu's action plates, its prompts (YES/NO, warning) and its build-up list | `port/src/battlemenu/weapon_menu.cpp` (`PortWeaponMenuDraw`, `SetWeaponActions`, `SetWeaponPrompt`, `SetWeaponWarning`, `SetBuildUpList`) | The plates, EQUIP lit, REPAIR hovered and used, DUMP and its question, Upgrade's question, the build-up list, two builds, pixel for pixel; the centred warning and the list's scroll bar (a pack's chart with more than five targets) weren't reached |
| The message windows' frames and marks: the help windows (`game:help_window`: `MenuHelpWinDraw`, and `AddMenuHelpWin` for the framework's trees), a message's stay frame through retail's plain call (`AddMesStayFrame`), the speech bubble (`game:speech_bubble`: its four dark outline passes, its shadow, a dim whole under its nine pieces shaded from the middle out, each along retail's diagonal; one a pixel short goes to retail's call) and the marks over the text (`game:message_marks`: the page arrow, the end mark, the choice window's arrows and the hand). The text, laid out as retail laid it (`ClsMes::AddMesText`), is batches on the canvas in retail's order: its button symbols, its sprites from the gaiji texture as the one batch retail drew, its letters (Chronicle Sharp's) and the TrueType path's edges and fills. The bubble's picture is still made as retail made it (`MakeFukidashi`, into its render target) | `port/src/game/clsmes.cpp` (`ClsMes::DrawMesWin`, `SetBubble`, `SetMarks`), `port/src/game/memcard.cpp` | Seventeen screens with help windows and message frames (the shops, storage, the item and dungeon menus, Register Name, the quick change, save, the ring, options, the Georama menu, DUMP's question, trash, Quit, the title) and a villager's bubble growing and open with the hand at its choices, two builds, pixel for pixel; the bubble at every size and the marks, the choice window's too, are compared in a test; a button symbol in a message and the TrueType path (drawn where Chronicle Sharp is missing) weren't reached |
| The event item board (`game:event_items`: the slots, their items, the frame, its bar and the cursor); its words stay the game's messages | `port/src/game/menu_save.cpp` (`EventItemSelectDraw`, `SetEventSlots`, `SetEventBoardFrame`) | The bait board and the rods', opened by `--town-menu 9` and `11`: fading in, scrolled down its rows and back, and left, two builds, pixel for pixel; an event's own items (the rods' board with another list) and an item refused weren't reached |
| What lies over the world map (`game:world_map`: the marks, the hand, the place's window, the question's, the title), the Escape Powder's plate (`game:escape_powder`) and a weapon's abilities (`game:weapon_abilities`, in the weapon menu's scene); the map is the 3D renderer's and the messages stay retail's drawing | `port/src/battlemenu/move_menu.cpp` (`PortDrawMenuMove`), `port/src/game/battlemenu.cpp` (`SetWorldMapMarks`, `SetEscapePowder`, `SetWeaponAbilities`) | The map unrolling, its cursor round five places, one asked about, and left; the dungeon's question with the plate, fading in and answered; the weapon menu, two builds, pixel for pixel; a weapon with abilities and the map a town's gate opens, with its title, weren't reached (the abilities are compared in a test) |
| The menus' remaining pieces: the dungeon menu's yes/no plate, the repair and power-up counts, the item cursor's arrows; the weapon menu's tag boards, equip mark, the weapon's shadow, the faces and the list's arrows; the empty slot's frame, the weapon's stars and option icons, the escape picture over its black; the ring and the Georama menu's icons, with their words, frame and hand (`game:menu_ring`, `game:georama_menu`, `game:menu_icon`), the town or floor behind the menus (`game:menu_backdrop`), a picture over the whole screen (`game:full_picture`, `DrawFullSizePicture`) and the manual's pages and arrows (`game:manual_pages`). `DrawMenuNumber` draws a tree; the frame picture's tints (`FadeTexX`, the Atla board's fades, the weapon list's darkened frame) are pictures, shaded where retail shaded them, the GS's TEXA set either side as retail set it. Three retail weapon drawers the weapon menu had replaced (`DrawWeaponNameBoard`, `WeaponNameDraw`, `DrawWeaponTagBoard`) are removed | `port/src/game/battlemenu.cpp`, `port/src/battlemenu/weapon_menu.cpp`, `port/src/game/menu_misc.cpp`, `port/src/game/menu_manual.cpp`, `port/src/game/memcard.cpp`, `port/src/game/menu_draw.cpp` | The weapon menu (list, actions, repair, upgrade, build-up, DUMP's question, the warning), the Atla board (opening, moving, the Georama parts, the town, scrolling, a part held), the world and dungeon maps' prompts, the item menu, its trash, the dungeon menu, the shops, storage, the journal's manual, the Georama menu, the quick change and the ring, two builds, pixel for pixel; the escape question and picture, the yes/no plate and the item cursor's arrows weren't reached |
| The town's: the Georama analysis (`game:analysis_back`, `_bars`, `_line`, `_headings`), the Georama cursor and the part's plate (`game:map_cursor`, `game:part_plate`), the part's stock gauge (`game:part_stock`), the fades and black fills (`game:screen_fill`: `EdFadeInOut`, the loads', the title's and the town's, and an event's filter), the event pictures (`game:event_picture`, turned through the event pictures' turned call; the frame picture's sides a draw step) | `port/src/game/editmenu.cpp`, `port/src/game/editloop.cpp`, `port/src/game/editloop3.cpp`, `port/src/game/dispctrl.cpp`, `port/src/game/title/dispfade.cpp`, `port/src/ui/menu_mouse.cpp` | The Georama analysis opening and open, Georama mode's cursor, a part chosen to place, the parts' page, an interior, the fades of a town and a floor as they begin, and the title, two builds, pixel for pixel (but for Georama mode's scenery, which differs from run to run); the analysis page's pieces, the stock gauge and the event pictures, turned too, are compared in a test |
| The title, the opening and the attract: the title's logo, its menu's plates and the press-start line, the sparkles, the opening's PAUSE over its shade and its pictures (the explanation's backdrop and captions, the stars), the attract's press-start line, the title's fades, and the boot warning, as scenes (`game:title_logo`, `game:title_rights`, `game:title_start`, `game:title_spark`, `game:attract_title`, `game:attract_start`, `game:opening_flash`, `game:opening_still`, `game:opening_star`, `game:opening_book`, `game:opening_words`, `game:opening_pause`, `game:boot_warning`; its menu's plates are a tree of `src/title/title_menu.cpp`'s, and its fades `game:screen_fill`), given their values in the title units' own rectangles (`title/title_tree.hpp`: `DrawTitleScene`); the East King's pictures through `DrawFullSizePicture`. The frames drawn back over themselves at low alpha (the opening's, the attract's and the title's feedback) are the renderer's effect and stay its own; so does the area card, drawn by the loading present outside the game's frame with a state of its own, which the canvas, drawing under the game's sprite state, doesn't give | `port/src/game/title/` (`title.cpp`, `titleloop.cpp`, `sprite.cpp`, `opening.cpp`, `op_a.cpp`, `op_d.cpp`, `rushmovi.cpp`, `dispfade.cpp`, `title_tree.cpp`), `port/src/game/main.cpp` | The title (plain, fading in, its menu early and late, Exit's question), the load list, the language select, the opening at twelve moments and the attract at ten, two builds, pixel for pixel but for the last spark behind the title's light, whose strength the game read from past its table's end; the opening's PAUSE, the explanation's pictures, the East King and the boot warning weren't reached, and all but the East King are compared in a test |
| The last of retail's screens drawn straight away: the menus' full-screen fills and fades (`AllFillBoxForMenu`, so `AllFadeForMenu`), the frame picture behind the menus (`FrameImageDraw`, the ring's), the ring's icons and their painted names, the world map's title, the dungeon's curtain and its event fill; the framework's `Picture`, `ScreenFill`, `MenuHand` (at the pointer), `MenuHeader`'s icon and `TextureButton`. Left on retail's own drawing: the calls the canvas makes (`DrawMenu2DSprite`, `set2DSprite`, the gradients) and the swaps they run (a painted title's icon), the renderer's effects (the lens flare, the fire's raster, the frames drawn back over themselves), and the dungeon's debug panels | `port/src/game/menu_draw.cpp`, `port/src/battlemenu/`, `port/src/game/dispctrl.cpp`, `port/src/game/dun/gameloop.cpp`, `port/src/ui/framework/` | Forty-seven scenes across every screen moved in S4 (the ring fading in and settled, the menus' fades, the allies page, save, options from the menu and the title, the world map, a dungeon's first floor, and the earlier slices' screens again), two builds, pixel for pixel; the dungeon's event fill and `TextureButton` weren't reached |
