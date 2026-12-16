// UI scene and theme documents (ui/node/scene_document): a document becomes a control tree with its places, looks, texts and actions,
// and one that can't be used says why. Built without laying text out, so nothing here needs the game's data.

#include <gtest/gtest.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "data_fixture.hpp"
#include "gfx/gfx.hpp"
#include "platform/datapacks.hpp"
#include "platform/paths.hpp"
#include "quest/documents.hpp"
#include "quest/framework.hpp"
#include "ui/node/containers.hpp"
#include "ui/node/retail.hpp"
#include "ui/node/root.hpp"
#include "ui/node/screen_values.hpp"
#include "ui/node/scene_document.hpp"
#include "ui/node/widgets.hpp"

namespace {

using namespace dc::ui::node;

class RecordingActions final : public SceneActions {
public:
    void Close() override { done.emplace_back("close"); }
    void OpenScene(std::string_view id) override { done.push_back("open " + std::string(id)); }
    void SetQuestStage(std::string_view quest, std::string_view stage) override { done.push_back("stage " + std::string(quest) + " " + std::string(stage)); }
    void SetGameFlag(int flag, bool on) override { done.push_back((on ? "set " : "clear ") + std::to_string(flag)); }
    void PlaySound(std::string_view name) override { done.push_back("sound " + std::string(name)); }

    std::vector<std::string> done;
};

constexpr std::string_view kBoard = R"({
  "schema_version": 2, "kind": "ui_scene", "id": "test:board",
  "text": { "title": "Notice Board", "take": "Take it", "leave": "Leave" },
  "root": {
    "type": "panel", "name": "board", "preset": "center", "size": [300, 200],
    "looks": { "styles": { "panel": { "retail_window": "paper", "margins": 12 } } },
    "children": [
      { "type": "label", "name": "title", "text": "title", "position": [20, 10], "align": "center" },
      { "type": "vbox", "name": "choices", "position": [20, 60], "size": [260, 100], "children": [
        { "type": "plate_button", "name": "take", "text": "take", "plate": "amber_gold", "focused": true,
          "on_pressed": [{ "quest_stage": { "quest": "test:notice", "stage": "taken" } }, { "set_flag": 12 }, "close"] },
        { "type": "button", "name": "leave", "text": "leave", "on_pressed": [{ "play_sound": "menu_refuse" }, { "open_scene": "test:other" }] }
      ] },
      { "type": "menu_hand", "hand_offset": [-34, 3] }
    ]
  }
})";

TEST(UiSceneDocument, ASceneBecomesATreeWithItsPlacesTextsAndLooks) {
    const auto       scene = ParseSceneDocument(kBoard);
    RecordingActions actions;
    Control         *focus = nullptr;
    auto             top = BuildScene(*scene, actions, &focus);
    ASSERT_EQ(top->ChildCount(), 1u);
    auto *board = top->Find<Panel>("board");
    ASSERT_NE(board, nullptr);
    EXPECT_EQ(board->anchors, (Anchors{0.5f, 0.5f, 0.5f, 0.5f}));
    EXPECT_EQ(board->offsets, (Margins{-150.0f, -100.0f, 150.0f, 100.0f})) << "300 by 200 about the middle";
    EXPECT_NE(board->ThemeStyleBox("panel"), nullptr);
    EXPECT_EQ(board->ThemeStyleBox("panel")->content_margins, (Margins{12.0f, 12.0f, 12.0f, 12.0f}));

    auto *title = top->Find<Label>("board/title");
    ASSERT_NE(title, nullptr);
    EXPECT_EQ(title->Text(), "Notice Board") << "the English, while no language file says otherwise";
    EXPECT_EQ(title->horizontal_alignment, HAlign::Center);

    auto *take = top->Find<PlateButton>("board/choices/take");
    ASSERT_NE(take, nullptr);
    EXPECT_EQ(focus, take);
    EXPECT_EQ(take->style.preset, dc::ui::ButtonPreset::AmberGold);
    EXPECT_EQ(take->focus_mode, FocusMode::All);
}

TEST(UiSceneDocument, ButtonsRunTheirActionsInOrder) {
    const auto       scene = ParseSceneDocument(kBoard);
    RecordingActions actions;
    auto             top = BuildScene(*scene, actions);
    top->Find<PlateButton>("board/choices/take")->Press();
    EXPECT_EQ(actions.done, (std::vector<std::string>{"stage test:notice taken", "set 12", "close"}));
    actions.done.clear();
    top->Find<Button>("board/choices/leave")->Press();
    EXPECT_EQ(actions.done, (std::vector<std::string>{"sound menu_refuse", "open test:other"}));
}

TEST(UiSceneDocument, AThemeDocumentChangesLooksOverTheRetailTheme) {
    ParseThemeDocument(R"({ "schema_version": 2, "kind": "ui_theme", "id": "test:dark",
      "types": { "Label": { "colors": { "font_color": "gold" }, "font_sizes": { "font_size": 0.8 } },
                 "Panel": { "styles": { "panel": { "flat": { "background": [10, 20, 30, 200], "border": 2 } } } } } })");
    const auto scene = ParseSceneDocument(R"({ "schema_version": 2, "kind": "ui_scene", "id": "test:themed", "theme": "test:dark",
      "text": { "hi": "Hello" },
      "root": { "type": "panel", "preset": "full_rect", "children": [ { "type": "label", "name": "hi", "text": "hi" } ] } })");
    RecordingActions actions;
    auto             top = BuildScene(*scene, actions);
    auto            *label = top->Find<Label>("hi");
    ASSERT_EQ(label, nullptr) << "the panel has no name, so its label is under an unnamed control";
    const Control &panel = top->Child(0);
    const auto    &hi = static_cast<const Label &>(panel.Child(0));
    EXPECT_EQ(hi.ThemeColor("font_color"), GameTextColor(dc::ui::ColorGold));
    EXPECT_FLOAT_EQ(hi.ThemeFontSize("font_size"), 0.8f);
    EXPECT_NE(hi.ThemeFont("font"), nullptr) << "the font still from the theme under it";
}

TEST(UiSceneDocument, ADocumentThatCannotBeUsedSaysWhere) {
    const auto refused = [](std::string_view json) -> std::string {
        try {
            ParseSceneDocument(json);
        } catch (const std::runtime_error &error) {
            return error.what();
        }
        return "accepted";
    };
    EXPECT_EQ(refused(R"({"id": "t:a", "root": {"type": "spinner"}})"), "root.type: no control type is called spinner");
    EXPECT_EQ(refused(R"({"id": "t:b", "root": {"type": "label", "text": "missing"}})"), "root.text: no text called missing");
    EXPECT_EQ(refused(R"({"id": "t:c", "root": {"type": "button", "on_pressed": [{"teleport": 1}]}})"),
              "root.on_pressed[0]: is not an action (\"close\", open_scene, quest_stage, set_flag, clear_flag or play_sound)");
    EXPECT_EQ(refused(R"({"id": "t:d", "root": {"type": "texture_rect", "picture": "icons/fish.jpg"}})"),
              "root.picture: is not a retail picture (\"retail:<name>\") or a pack's .png or .ktx2");
    EXPECT_EQ(refused(R"({"id": "t:d2", "root": {"type": "texture_rect", "picture": "icons/fish.png"}})"),
              "root.picture: icons/fish.png is in no pack");
    EXPECT_EQ(refused(R"({"id": "t:e", "theme": "nope", "root": {"type": "control"}})"), "theme: no ui_theme is called nope");
    EXPECT_EQ(refused(R"({"id": "t:f", "root": {"type": "control", "children": [{"type": "button", "on_pressed": {"set_flag": 9000}}]}})"),
              "root.children[0].on_pressed[0]: names no game flag (0 to 8191)");
    EXPECT_EQ(refused(R"({"id": "t:g", "root": {"type": "panel", "looks": {"styles": {"panel": {"flat": {}, "retail_window": "paper"}}}}})"),
              "root.looks.styles.panel: is more than one kind of style (flat, retail_window, picture or empty)");
    EXPECT_EQ(refused(R"({"id": "t:h", "root": {"type": "grid", "columns": 0}})"), "root.columns: is not from 1 to 64");
    EXPECT_EQ(refused(R"({"id": "T:Board", "root": {"type": "control"}})"), "id: T:Board is not lower-case letters, digits, _ and :");
}

// A pack's picture is read as the document is, so a texture_rect knows its size before anything is drawn.
TEST(UiSceneDocument, APacksPictureIsReadWithItsSize) {
    namespace fs = std::filesystem;
    const fs::path root = dc::test::datafix::TempDir("ui_scene_pictures");
    fs::create_directories(root / "data");
    fs::create_directories(root / "datapacks/art/ui");
    const std::vector<std::uint8_t> pixels(6 * 3 * 4, 0x80);
    ASSERT_TRUE(gfx::WritePng(root / "datapacks/art/ui/board.png", pixels.data(), 6, 3));
    std::ofstream(root / "datapacks/art/ui/broken.png") << "not a picture";
    std::ofstream(root / "datapacks/datapacks.json") << R"({"schema_version": 1, "load_order": ["art"]})";
    dc::platform::datapacks::Load(root / "data", {});
    struct Cleanup {
        fs::path root;
        ~Cleanup() {
            dc::platform::datapacks::Clear();
            std::error_code ignored;
            fs::remove_all(root, ignored);
        }
    } cleanup{root};

    const auto scene = ParseSceneDocument(R"({"id": "t:art", "root": {"type": "texture_rect", "name": "art", "picture": "ui/board.png"}})");
    RecordingActions actions;
    auto             top = BuildScene(*scene, actions, nullptr);
    auto            *art = top->Find<TextureRect>("art");
    ASSERT_NE(art, nullptr);
    EXPECT_TRUE(static_cast<bool>(art->texture));
    EXPECT_EQ(art->texture.size, (Vec2{6.0f, 3.0f}));
    EXPECT_EQ(art->CombinedMinimumSize(), (Vec2{6.0f, 3.0f}));

    try {
        ParseSceneDocument(R"({"id": "t:broken", "root": {"type": "texture_rect", "picture": "ui/broken.png"}})");
        ADD_FAILURE() << "a file that isn't a picture was taken";
    } catch (const std::runtime_error &error) {
        EXPECT_TRUE(std::string_view(error.what()).starts_with("root.picture: ui/broken.png ")) << error.what();
    }
}

} // namespace

namespace {

TEST(UiSceneDocument, AHudSceneShowsWhereAndWhileItsQuestSays) {
    dc::quest::Clear();
    dc::quest::RegisterDocument(nlohmann::json::parse(R"({
        "schema_version": 2, "kind": "quest", "id": "test:hudq", "stages": ["open", "taken"],
        "options": [{ "npc": {}, "label": "ask", "steps": ["close"] }], "text": { "ask": "Ask" } })"));
    const auto scene = ParseSceneDocument(R"({ "id": "test:tracker",
      "hud": { "where": ["dungeon"], "when": { "quest": "test:hudq", "stages": ["taken"] } },
      "text": { "line": "Notice: %1" },
      "root": { "type": "label", "name": "line", "text": "line", "args": [{ "quest_stage": "test:hudq" }] } })");
    EXPECT_FALSE(HudShows(*scene, HudPlace::Dungeon)) << "its quest not yet taken";
    EXPECT_TRUE(dc::quest::ChangeStage("test:hudq", "taken"));
    EXPECT_TRUE(HudShows(*scene, HudPlace::Dungeon));
    EXPECT_FALSE(HudShows(*scene, HudPlace::Town)) << "not where it says";
    const auto huds = HudScenes();
    EXPECT_NE(std::ranges::find(huds, scene), huds.end());

    // Its text kept to the quest's stage each tick.
    RecordingActions actions;
    Root             root;
    root.Content().AddChild(BuildScene(*scene, actions));
    auto *line = root.Content().Child(0).Find<Label>("line");
    ASSERT_NE(line, nullptr);
    EXPECT_EQ(line->Text(), "Notice: taken");
    EXPECT_TRUE(dc::quest::ChangeStage("test:hudq", "open"));
    root.Process();
    EXPECT_EQ(line->Text(), "Notice: open");
    dc::quest::Clear();
}

TEST(UiSceneDocument, AValueThatCannotBeReadSaysWhere) {
    const auto refused = [](std::string_view json) -> std::string {
        try {
            ParseSceneDocument(json);
        } catch (const std::runtime_error &error) {
            return error.what();
        }
        return "accepted";
    };
    EXPECT_EQ(refused(R"({"id": "t:v1", "text": {"a": "%1"}, "root": {"type": "label", "text": "a", "args": [{"game_number": 40}]}})"),
              "root.args[0].game_number: is not from 0 to 31");
    EXPECT_EQ(refused(R"({"id": "t:v2", "hud": {"where": ["sky"]}, "root": {"type": "control"}})"), "hud.where[0]: can't be sky");
    EXPECT_EQ(refused(R"({"id": "t:v3", "text": {"a": "%1"}, "root": {"type": "label", "text": "a", "args": ["luck"]}})"),
              "root.args[0]: is not a value (quest_stage, quest_var, money, item_count or game_number)");
}

} // namespace

namespace {

TEST(UiSceneDocument, AJournalPageIsListedUnderItsLabel) {
    const auto scene = ParseSceneDocument(R"({ "id": "test:notes", "journal": { "label": "tab" },
      "text": { "tab": "Notes" }, "root": { "type": "panel" } })");
    const auto &pages = JournalScenes();
    EXPECT_NE(std::ranges::find(pages, scene), pages.end());
    EXPECT_EQ(JournalLabel(*scene), "Notes");

    const auto refused = [](std::string_view json) -> std::string {
        try {
            ParseSceneDocument(json);
        } catch (const std::runtime_error &error) {
            return error.what();
        }
        return "accepted";
    };
    EXPECT_EQ(refused(R"({"id": "t:j1", "journal": {"label": "missing"}, "root": {"type": "control"}})"), "journal.label: no text called missing");
    EXPECT_EQ(refused(R"({"id": "t:j2", "hud": {}, "journal": {"label": "a"}, "text": {"a": "A"}, "root": {"type": "control"}})"),
              "journal: a scene is a HUD or a journal page, not both");
}

// The game's own screens: a scene's controls kept to values its screen publishes by name, a part placed by another scene with its values
// under a name, and a control repeated over a list of values.
TEST(UiSceneDocument, BindsKeepControlsToTheScreensValues) {
    ParseSceneDocument(R"({ "schema_version": 2, "kind": "ui_scene", "id": "test:coins",
      "root": { "type": "control", "name": "coins", "bind": { "position": "at", "alpha": "alpha" }, "children": [
        { "type": "texture_rect", "name": "plate", "picture": "retail:perbrd", "region": [352, 192, 26, 28], "expand": true,
          "position": [0, 2], "size": [26, 27], "call": "plain", "flip": ["v"] },
        { "type": "sprite_number", "name": "amount", "picture": "retail:perbrd", "digits": [0, 220, 12, 12], "position": [85, 8],
          "rows": [10, 400], "bind": { "number": "amount" } } ] } })");
    const auto scene = ParseSceneDocument(R"({ "schema_version": 2, "kind": "ui_scene", "id": "test:screen",
      "root": { "type": "control", "name": "screen", "children": [
        { "type": "scene", "scene": "test:coins", "name": "money", "values": "money", "position": [300, 200] },
        { "type": "texture_rect", "name": "slot", "picture": "retail:status", "region": [296, 0, 44, 44], "expand": true,
          "position": [34, 31], "size": [44, 44], "repeat": { "over": "slots", "max": 3, "step": [64, 0] },
          "bind": { "visible": "filled", "region": "frame" } },
        { "type": "game_draw", "name": "model", "bind": { "draw": "model" } } ] } })");
    RecordingActions actions;
    SceneBinds       binds;
    auto             top = BuildScene(*scene, actions, nullptr, &binds);

    auto *plate = top->Find<TextureRect>("screen/money/coins/plate");
    ASSERT_NE(plate, nullptr) << "a part's controls by their path under the node that placed it";
    EXPECT_EQ(plate->sprite_call, SpriteCall::Plain);
    EXPECT_TRUE(plate->flip_v);
    auto *amount = top->Find<SpriteNumber>("screen/money/coins/amount");
    ASSERT_NE(amount, nullptr);
    EXPECT_FLOAT_EQ(amount->clip_top, 10.0f);
    EXPECT_FLOAT_EQ(amount->clip_bottom, 400.0f);
    auto *slot = top->Find<TextureRect>("screen/slots/2/slot");
    ASSERT_NE(slot, nullptr) << "by the list, its index and its own name";

    ScreenValues values;
    int          drawn = 0;
    values.Set("money.at", Vec2{10.0f, 20.0f});
    values.Set("money.alpha", 0.5);
    values.Set("money.amount", 1234.0);
    values.Set("slots", 2.0);
    values.Set("slots.1.filled", false);
    values.Set("slots.2.region", Rect2{0.0f, 0.0f, 8.0f, 8.0f});
    values.Set("model", ScreenStep([&drawn](Canvas &, const Color &) { drawn++; }));
    binds.Apply(values);
    Control *coins = top->Find<Control>("screen/money/coins");
    EXPECT_EQ(coins->offsets.left, 10.0f);
    EXPECT_EQ(coins->offsets.top, 20.0f);
    EXPECT_FLOAT_EQ(coins->modulate.a, 0.5f);
    EXPECT_EQ(amount->number, 1234);
    EXPECT_TRUE(top->Find<Control>("screen/slots/0")->visible);
    EXPECT_TRUE(top->Find<Control>("screen/slots/1")->visible);
    EXPECT_FALSE(top->Find<Control>("screen/slots/2")->visible) << "as many shown as the count says";
    EXPECT_TRUE(top->Find<Control>("screen/slots/0")->Child(0).visible) << "no value: as the document gives it";
    EXPECT_FALSE(top->Find<Control>("screen/slots/1")->Child(0).visible);
    EXPECT_EQ(slot->region, (Rect2{296.0f, 0.0f, 44.0f, 44.0f})) << "slots.2.region is named, but under its own index's name only";
    EXPECT_EQ(top->Find<Control>("screen/slots/2")->offsets.left, 128.0f) << "two steps from the first";

    values.Set("slots.2.frame", Rect2{0.0f, 0.0f, 8.0f, 8.0f});
    values.Set("slots", 3.0);
    binds.Apply(values);
    EXPECT_EQ(slot->region, (Rect2{0.0f, 0.0f, 8.0f, 8.0f}));
    EXPECT_TRUE(top->Find<Control>("screen/slots/2")->visible);

    values.Clear();
    binds.Apply(values);
    EXPECT_EQ(coins->offsets.left, 0.0f) << "a value no longer published: back to the document's";
    EXPECT_EQ(amount->number, 0);
    EXPECT_EQ(slot->region, (Rect2{296.0f, 0.0f, 44.0f, 44.0f}));
    EXPECT_EQ(drawn, 0) << "a step runs only as its control draws";
}

TEST(UiSceneDocument, PartsAndBindsThatCannotBeUsedSayWhere) {
    const auto refused = [](std::string_view json) -> std::string {
        try {
            ParseSceneDocument(json);
        } catch (const std::runtime_error &error) {
            return error.what();
        }
        return "accepted";
    };
    EXPECT_EQ(refused(R"({"id": "t:p1", "root": {"type": "scene", "scene": "t:none"}})"), "root.scene: no ui_scene is called t:none");
    EXPECT_EQ(refused(R"({"id": "t:p2", "root": {"type": "control", "bind": {"region": "r"}}})"), "root.bind.region: is not a property a Control binds");
    EXPECT_EQ(refused(R"({"id": "t:p3", "root": {"type": "control", "repeat": {"over": "a", "max": 0}}})"), "root.repeat.max: is not a whole number from 1 to 256");
    EXPECT_EQ(refused(R"({"id": "t:p5", "root": {"type": "control", "bind": {"alpha": "a", "modulate": "m"}}})"),
              "root.bind: binds both alpha and modulate, which set the same thing");
    EXPECT_EQ(refused(R"({"id": "t:p6", "root": {"type": "control", "preset": "center", "size": [4, 4], "bind": {"position": "p"}}})"),
              "root.bind: binds the place of a control a preset or anchors place: give it a position");
    EXPECT_EQ(refused(R"({"id": "t:p8", "text": {"a": "%1"}, "root": {"type": "label", "text": "a", "args": ["money"], "bind": {"text": "t"}}})"),
              "root.bind: binds the text of a control whose args write it");
    EXPECT_EQ(refused(R"({"id": "t:p9", "root": {"type": "texture_rect"}})"), "root: no picture") << "unless it's bound";
    EXPECT_EQ(refused(R"({"id": "t:p10", "root": {"type": "texture_rect", "bind": {"picture": "p"}}})"), "accepted");
    EXPECT_EQ(refused(R"({"id": "t:p11", "root": {"type": "texture_rect", "picture": "retail:x", "shade": [[1, 2, 3]]}})"),
              "root.shade: is not two colours, [left, right] or a top and a bottom, nor four corners'");
    EXPECT_EQ(refused(R"({"id": "t:p20", "root": {"type": "texture_rect", "picture": "retail:x", "modulate": [511, 0, 0]}})"),
              "root.modulate: has a channel outside 0 to 510");
    EXPECT_EQ(refused(R"({"id": "t:p21", "root": {"type": "texture_rect", "picture": "retail:x", "modulate": [0, 0, 0, 256]}})"),
              "root.modulate: has an alpha outside 0 to 255");
    EXPECT_EQ(refused(R"({"id": "t:p12", "root": {"type": "texture_rect", "picture": "retail:x", "call": "plain", "shade": [[1, 2, 3], [4, 5, 6]]}})"),
              "root.shade: is drawn through a call of its own, not the one named");
    EXPECT_EQ(refused(R"({"id": "t:p13", "root": {"type": "texture_rect", "picture": "retail:x", "shade": {"top": [1, 2, 3]}}})"), "root.shade: no bottom");
    EXPECT_EQ(refused(R"({"id": "t:p14", "root": {"type": "color_rect", "color": [1, 2, 3], "shade": [[1, 2, 3], [4, 5, 6]]}})"),
              "root.shade: is drawn in place of the color given too");
    EXPECT_EQ(refused(R"({"id": "t:p17", "root": {"type": "color_rect", "box": true, "shade": [[1, 2, 3], [4, 5, 6]]}})"),
              "root.shade: is drawn in place of the box given too");
    EXPECT_EQ(refused(R"({"id": "t:p18", "root": {"type": "control", "bind": {"color": "c"}}})"), "root.bind.color: is not a property a Control binds");
    EXPECT_EQ(refused(R"({"id": "t:p19", "root": {"type": "color_rect", "shade": [[1, 2, 3], [4, 5, 6]], "bind": {"color": "c"}}})"),
              "root.bind.color: is a colour the shade is drawn in place of");
    EXPECT_EQ(refused(R"({"id": "t:p15", "root": {"type": "control", "bind": {"width": "w", "rect": "r"}}})"),
              "root.bind: binds both width and rect, which set the same thing");
    EXPECT_EQ(refused(R"({"id": "t:p16", "root": {"type": "control", "preset": "full_rect", "bind": {"width": "w"}}})"),
              "root.bind: binds the place of a control a preset or anchors place: give it a position");
    EXPECT_EQ(refused(R"({"id": "t:p7", "root": {"type": "sprite_number", "picture": "retail:x", "digits": [0, 0, 8, 8], "number": 1.5}})"),
              "root.number: is not a whole number");
    EXPECT_EQ(refused(R"({"id": "t:p4", "root": {"type": "texture_rect", "picture": "retail:x", "call": "loud"}})"),
              "root.call: can't be loud");
    constexpr std::string_view kNoFade = "root.bind.fade: is drawn in place of the shade or through a call of its own, not the one named";
    EXPECT_EQ(refused(R"({"id": "t:p22", "root": {"type": "texture_rect", "picture": "retail:x", "shade": [[1, 2, 3], [4, 5, 6]], "bind": {"fade": "f"}}})"), kNoFade);
    EXPECT_EQ(refused(R"({"id": "t:p23", "root": {"type": "texture_rect", "picture": "retail:x", "call": "plain", "bind": {"fade": "f"}}})"), kNoFade);
    EXPECT_EQ(refused(R"({"id": "t:p24", "root": {"type": "color_rect", "bind": {"fade": "f"}}})"), "root.bind.fade: is not a property a ColorRect binds");
    EXPECT_EQ(refused(R"({"id": "t:p27", "root": {"type": "color_rect", "bind": {"left": "l"}}})"), "root.bind.left: is a side of a shade, and the document gives none");
    EXPECT_EQ(refused(R"({"id": "t:p28", "root": {"type": "texture_rect", "picture": "retail:x", "call": "plain", "turn": {"pivot": [1, 2]}}})"),
              "root.turn: is drawn in place of the call given too");
    EXPECT_EQ(refused(R"({"id": "t:p29", "root": {"type": "texture_rect", "picture": "retail:x", "turn": {"angle": 1}}})"), "root.turn: no pivot");
    EXPECT_EQ(refused(R"({"id": "t:p30", "root": {"type": "texture_rect", "picture": "retail:x", "bind": {"angle": "a"}}})"),
              "root.bind.angle: is a turned picture's angle, and the document gives no turn");
    EXPECT_EQ(refused(R"({"id": "t:p31", "root": {"type": "texture_rect", "picture": "retail:x", "stretch": "tile", "flip": ["h"]}})"),
              "root.stretch: tiles the picture, which flip isn't for");
    EXPECT_EQ(refused(R"({"id": "t:p35", "root": {"type": "texture_rect", "picture": "retail:x", "region": [0, 0, 1, 16], "stretch": "tile"}})"),
              "root.stretch: tiles a region less than 4 texels across or down");
    EXPECT_EQ(refused(R"({"id": "t:p36", "root": {"type": "color_rect", "shade": {"corners": [[1, 2, 3], [1, 2, 3], [1, 2, 3], [1, 2, 3]], "diagonal": "falling"}}})"),
              "root.shade.diagonal: is a picture's shade's: a fill has no triangles to choose");
    EXPECT_EQ(refused(R"({"id": "t:p37", "root": {"type": "texture_rect", "picture": "retail:x", "shade": {"corners": [[1, 2, 3]]}}})"),
              "root.shade.corners: is not four corners' colours");
    EXPECT_EQ(refused(R"({"id": "t:p38", "root": {"type": "texture_rect", "picture": "retail:x", "bind": {"pivot": "p"}}})"),
              "root.bind.pivot: is a turned picture's pivot, and the document gives no turn");
    EXPECT_EQ(refused(R"({"id": "t:p34", "root": {"type": "texture_rect", "picture": "retail:x", "stretch": "tile", "bind": {"flip_h": "r"}}})"),
              "root.bind.flip_h: isn't for a picture that tiles");
    EXPECT_EQ(refused(R"({"id": "t:p32", "root": {"type": "tile_map", "picture": "retail:x"}})"), "root: no region");
    EXPECT_EQ(refused(R"({"id": "t:p33", "root": {"type": "tile_map", "picture": "retail:x", "region": [0, 0, 8, 8], "sheet_columns": 0}})"),
              "root.sheet_columns: is not a whole number from 1");
    EXPECT_EQ(refused(R"({"id": "t:p25", "root": {"type": "caption_title", "picture": "retail:x", "region": [0, 0, 8, 8]}})"), "root: no letters");
    EXPECT_EQ(refused(R"({"id": "t:p26", "root": {"type": "caption_title", "region": [0, 0, 8, 8], "letters": [0, 0, 8, 8]}})"), "root: no picture");
}

// A side of a shade from top to bottom keeps both its corners with no value; a turned picture's angle and a map's tiles keep to theirs.
TEST(UiSceneDocument, ShadesSidesTurnsAndTilesKeepToTheirValues) {
    const auto scene = ParseSceneDocument(R"({ "id": "test:turns", "root": { "type": "control", "name": "top", "children": [
        { "type": "color_rect", "name": "bar", "shade": { "top": [255, 0, 0], "bottom": [0, 0, 255] }, "bind": { "left": "side" } },
        { "type": "texture_rect", "name": "hand", "picture": "retail:x", "turn": { "pivot": [7, 8], "angle": 0.5, "call": "georama" }, "bind": { "angle": "facing" } },
        { "type": "tile_map", "name": "map", "picture": "retail:x", "region": [2, 4, 16, 8], "sheet_columns": 8, "call": "plain", "bind": { "tiles": "cells" } } ] } })");
    RecordingActions actions;
    SceneBinds       binds;
    auto             top = BuildScene(*scene, actions, nullptr, &binds);
    auto            *bar = top->Find<ColorRect>("top/bar");
    auto            *hand = top->Find<TextureRect>("top/hand");
    auto            *map = top->Find<TileMap>("top/map");
    ASSERT_TRUE(bar != nullptr && hand != nullptr && map != nullptr);
    const Corners given = *bar->shade;
    ScreenValues  values;
    binds.Apply(values);
    EXPECT_EQ(*bar->shade, given);
    EXPECT_EQ(*hand->turn, (Turn{.pivot = {7.0f, 8.0f}, .angle = 0.5f, .call = TurnCall::Editor}));
    EXPECT_EQ(map->cell, (Vec2{16.0f, 8.0f})) << "its tiles' size, with none given";
    const Color green{0.0f, 1.0f, 0.0f, 1.0f};
    values.Set("side", green);
    values.Set("facing", -1.25);
    values.Set("cells", std::vector<MapTile>{{.column = 1, .row = 2, .frame = 9}});
    binds.Apply(values);
    EXPECT_EQ(*bar->shade, (Corners{green, given.top_right, green, given.bottom_right}));
    EXPECT_EQ(hand->turn->angle, -1.25f);
    ASSERT_EQ(map->tiles.size(), 1u);
    binds.Apply({});
    EXPECT_EQ(*bar->shade, given);
    EXPECT_EQ(hand->turn->angle, 0.5f);
    EXPECT_TRUE(map->tiles.empty());
}

// A picture's fade along its top and bottom edges kept to a value, drawn as the document has it with none; and a title in the captions' lettering kept
// to its text.
TEST(UiSceneDocument, FadesAndCaptionTitlesKeepToTheirValues) {
    const auto scene = ParseSceneDocument(R"({ "id": "test:fades", "theme": "retail_once", "text": { "load": "LOAD" },
      "root": { "type": "control", "name": "fades", "children": [
        { "type": "texture_rect", "name": "picture", "picture": "retail:x", "bind": { "fade": "edges" } },
        { "type": "color_rect", "name": "bar", "shade": [[255, 0, 0], [0, 0, 255]], "bind": { "left": "blink" } },
        { "type": "caption_title", "name": "title", "text": "load", "picture": "retail:x", "region": [1, 2, 80, 30], "letters": [6, 5, 72, 24], "space": 0.1,
          "bind": { "text": "said" } } ] } })");
    EXPECT_THROW(ParseThemeDocument(R"({ "schema_version": 2, "kind": "ui_theme", "id": "retail_once", "types": {} })"), std::runtime_error) << "the game's own";
    RecordingActions actions;
    SceneBinds       binds;
    auto             top = BuildScene(*scene, actions, nullptr, &binds);
    auto            *picture = top->Find<TextureRect>("fades/picture");
    auto            *title = top->Find<CaptionTitle>("fades/title");
    ASSERT_TRUE(picture != nullptr && title != nullptr);
    EXPECT_EQ(title->left, 6.0f);
    EXPECT_EQ(title->top, 5.0f);
    EXPECT_EQ(title->right, 72.0f);
    EXPECT_EQ(title->bottom, 24.0f);
    EXPECT_EQ(title->space, 0.1f);
    EXPECT_EQ(title->painted_region, (Rect2{1, 2, 80, 30}));
    ScreenValues values;
    binds.Apply(values);
    EXPECT_FALSE(picture->shade.has_value());
    EXPECT_EQ(title->text, "LOAD");
    auto *bar = top->Find<ColorRect>("fades/bar");
    ASSERT_TRUE(bar != nullptr && bar->shade.has_value());
    const Corners given = *bar->shade;
    values.Set("blink", Color{0.0f, 1.0f, 0.0f, 0.5f});
    binds.Apply(values);
    EXPECT_EQ(*bar->shade, Corners::Horizontal({0.0f, 1.0f, 0.0f, 0.5f}, given.top_right));
    values = {};
    binds.Apply(values);
    EXPECT_EQ(*bar->shade, given) << "the document's with no value";
    values.Set("edges", Vec2{0.25f, 1.0f});
    values.Set("said", std::string("CHARGER"));
    binds.Apply(values);
    ASSERT_TRUE(picture->shade.has_value());
    EXPECT_EQ(*picture->shade, Corners::Vertical({1.0f, 1.0f, 1.0f, 0.25f}, {1.0f, 1.0f, 1.0f, 1.0f}));
    EXPECT_EQ(title->text, "CHARGER");
    values = {};
    binds.Apply(values);
    EXPECT_FALSE(picture->shade.has_value());
}

// The game's own menus' look and words: the retail theme, a text by a key the game has already, a narrow painted plate and a stone banner, how bright
// they are, lit, and what they say kept to values.
TEST(UiSceneDocument, PlatesAndBannersKeepToTheirValues) {
    const auto scene = ParseSceneDocument(R"({ "id": "test:plates", "theme": "retail", "text": { "go": { "key": "test.go", "text": "GO" }, "stay": "STAY" },
      "root": { "type": "control", "name": "plates", "children": [
        { "type": "plate_button", "name": "go", "text": "go", "plate": "slate_blue", "thin": true, "brightness": 0.5, "bind": { "lit": "lit", "brightness": "glow" } },
        { "type": "plate_button", "name": "stay", "text": "stay", "bind": { "text": "said" } },
        { "type": "stone_banner", "name": "banner", "title_color": "yellow", "title_scale": 0.9, "bind": { "text": "said", "brightness": "glow" } } ] } })");
    EXPECT_THROW(ParseThemeDocument(R"({ "schema_version": 2, "kind": "ui_theme", "id": "retail", "types": {} })"), std::runtime_error) << "the game's own";
    const auto strings = UiDocumentStrings();
    EXPECT_NE(std::ranges::find(strings, std::pair<std::string, std::string>{"test.go", "GO"}), strings.end());
    EXPECT_NE(std::ranges::find(strings, std::pair<std::string, std::string>{"ui.test.plates.stay", "STAY"}), strings.end());
    RecordingActions actions;
    SceneBinds       binds;
    auto             top = BuildScene(*scene, actions, nullptr, &binds);
    EXPECT_EQ(top->theme, RetailTheme());
    auto *go = top->Find<PlateButton>("plates/go");
    auto *stay = top->Find<PlateButton>("plates/stay");
    auto *banner = top->Find<StoneBanner>("plates/banner");
    ASSERT_TRUE(go != nullptr && stay != nullptr && banner != nullptr);
    EXPECT_EQ(go->text, "GO");
    EXPECT_EQ(go->style.brightness, 64);
    EXPECT_TRUE(go->style.painted_text) << "the narrow plate's lettering";
    EXPECT_EQ(go->style.preset, dc::ui::ButtonPreset::SlateBlue);
    EXPECT_FALSE(stay->style.painted_text);
    EXPECT_EQ(banner->title_style.color, dc::ui::ColorYellow);
    ScreenValues values;
    values.Set("lit", true);
    values.Set("glow", 136.0 / 128.0);
    values.Set("said", std::string("WAIT"));
    binds.Apply(values);
    EXPECT_TRUE(go->lit);
    EXPECT_EQ(go->style.brightness, 136);
    EXPECT_EQ(stay->text, "WAIT");
    EXPECT_EQ(banner->title, "WAIT");
    EXPECT_EQ(banner->brightness, 136);
    values.Clear();
    binds.Apply(values);
    EXPECT_FALSE(go->lit);
    EXPECT_EQ(go->style.brightness, 64) << "as the document gives it";
    EXPECT_EQ(stay->text, "STAY");
}

// A bar as long as its screen says: the pieces anchored to it follow, and its place stays its own, or the one bound with it.
TEST(UiSceneDocument, ABoundWidthStretchesWhatIsAnchoredToIt) {
    const auto scene = ParseSceneDocument(R"({ "id": "test:bar", "root": { "type": "control", "name": "bar", "position": [30, 60], "size": [5, 16],
      "bind": { "width": "length", "position": "at" }, "children": [
        { "type": "color_rect", "name": "fill", "shade": { "top": [255, 0, 0], "bottom": [0, 0, 255] }, "preset": "full_rect" },
        { "type": "color_rect", "name": "end", "anchors": [1, 0, 1, 0], "offsets": [-8, 0, 2, 16] } ] } })");
    RecordingActions actions;
    SceneBinds       binds;
    Root             root;
    Control         &top = root.Content().AddChild(BuildScene(*scene, actions, nullptr, &binds));
    auto            *fill = top.Find<ColorRect>("bar/fill");
    auto            *end = top.Find<ColorRect>("bar/end");
    ASSERT_NE(fill, nullptr);
    ASSERT_NE(end, nullptr);
    EXPECT_EQ(fill->shade, Corners::Vertical({1.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 1.0f, 1.0f}));
    ScreenValues values;
    values.Set("length", 153.0);
    binds.Apply(values);
    root.Layout();
    EXPECT_EQ(fill->GetRect(), (Rect2{30, 60, 153, 16}));
    EXPECT_EQ(end->GetRect(), (Rect2{175, 60, 10, 16}));
    values.Set("at", Vec2{40.0f, 70.0f});
    values.Set("length", 20.0);
    binds.Apply(values);
    root.Layout();
    EXPECT_EQ(fill->GetRect(), (Rect2{40, 70, 20, 16}));
    EXPECT_EQ(end->GetRect(), (Rect2{52, 70, 10, 16}));
    values.Clear();
    binds.Apply(values);
    root.Layout();
    EXPECT_EQ(fill->GetRect(), (Rect2{30, 60, 5, 16})) << "as the document gives it";
}

// A part repeated: each copy kept to its own values, and nothing kept to one that isn't in the tree.
TEST(UiSceneDocument, ARepeatedPartKeepsEachCopyToItsOwnValues) {
    ParseSceneDocument(R"({ "id": "test:cell", "root": { "type": "control", "name": "cell", "bind": { "position": "at" }, "children": [
        { "type": "sprite_number", "name": "count", "picture": "retail:perbrd", "digits": [0, 0, 8, 8], "bind": { "number": "count" } } ] } })");
    const auto scene = ParseSceneDocument(R"({ "id": "test:cells", "root": { "type": "control", "name": "board", "children": [
        { "type": "scene", "scene": "test:cell", "name": "part", "values": "item", "repeat": { "over": "cells", "max": 2 } } ] } })");
    RecordingActions actions;
    SceneBinds       binds;
    auto             top = BuildScene(*scene, actions, nullptr, &binds);
    EXPECT_EQ(binds.Size(), 5u) << "a place and a number for each of the two, and the count";
    ScreenValues values;
    values.Set("cells.0.item.count", 3.0);
    values.Set("cells.1.item.count", 7.0);
    values.Set("cells.1.item.at", Vec2{5.0f, 6.0f});
    binds.Apply(values);
    ASSERT_NE(top->Find<SpriteNumber>("board/cells/1/part/cell/count"), nullptr);
    EXPECT_EQ(top->Find<SpriteNumber>("board/cells/0/part/cell/count")->number, 3);
    EXPECT_EQ(top->Find<SpriteNumber>("board/cells/1/part/cell/count")->number, 7);
    EXPECT_EQ(top->Find<Control>("board/cells/1/part/cell")->offsets.left, 5.0f);
}

// The money board as shipped, against the numbers retail's CommonMoneyBoardDraw drew it with.
TEST(UiSceneDocument, TheShippedMoneyBoardStandsWhereRetailDrewIt) {
    const std::filesystem::path path =
        std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() / "gameplay/ui/scenes/game.money_board.json";
    std::ifstream    file(path);
    const auto       scene = ParseSceneDocument(std::string(std::istreambuf_iterator<char>(file), {}));
    RecordingActions actions;
    SceneBinds       binds;
    Root             root;
    Control         &top = root.Content().AddChild(BuildScene(*scene, actions, nullptr, &binds));
    ScreenValues     values;
    values.Set("position", Vec2{355.0f, 288.0f});
    values.Set("money", 65535.0);
    values.Set("alpha", 0.5);
    binds.Apply(values);
    root.Layout();
    const auto piece = [&](const char *name, const Rect2 &dest, const Rect2 &source) {
        auto *picture = top.Find<TextureRect>(std::string("money_board/") + name);
        ASSERT_NE(picture, nullptr) << name;
        EXPECT_EQ(picture->GetRect(), dest) << name;
        EXPECT_EQ(picture->region, source) << name;
    };
    piece("left", {355, 290, 0x1A, 0x1B}, {0x160, 0xC0, 0x1A, 0x1C});
    piece("middle", {355 + 0x1A, 290, 0x2A, 0x1B}, {0x17A, 0xC0, 0x20, 0x1C});
    piece("right", {355 + 0x44, 290, 0x1A, 0x1B}, {0x19A, 0xC0, 0x1A, 0x1C});
    auto *amount = top.Find<SpriteNumber>("money_board/amount");
    ASSERT_NE(amount, nullptr);
    EXPECT_EQ(amount->GetRect().x, 355.0f + 0x55);
    EXPECT_EQ(amount->GetRect().y, 296.0f);
    EXPECT_EQ(amount->digits, (Rect2{0, 0xDC, 12, 12}));
    EXPECT_EQ(amount->number, 65535);
    EXPECT_FLOAT_EQ(top.Find<Control>("money_board")->modulate.a, 0.5f);
}

// Read at start-up: the game's own screens from the copy beside it, a pack's of one refused, and a part before the scene that names it
// whatever their files' order; two that name each other, neither.
TEST(UiSceneDocument, PacksCannotChangeTheGamesScreensAndPartsAreReadWhenNamed) {
    namespace fs = std::filesystem;
    const fs::path root = dc::test::datafix::TempDir("ui_scene_own");
    const fs::path scenes = root / "datapacks/mine/gameplay/ui/scenes";
    fs::create_directories(root / "data");
    fs::create_directories(scenes);
    std::ofstream(root / "datapacks/datapacks.json") << R"({"schema_version": 1, "load_order": ["mine"]})";
    const auto write = [&](const char *file, std::string_view body) {
        std::ofstream(scenes / file) << R"({"schema_version": 2, "kind": "ui_scene", )" << body << "}";
    };
    // The copy beside the game is read, whatever a pack's says; a broken one isn't, nor the pack's in its place.
    const fs::path shipped = PathsExecutable().parent_path() / "assets/gameplay/ui/scenes";
    fs::create_directories(shipped);
    struct Shipped {
        fs::path folder;
        ~Shipped() {
            std::error_code ignored;
            fs::remove(folder / "game.test_own.json", ignored);
            fs::remove(folder / "game.test_broken.json", ignored);
        }
    } shipped_files{shipped};
    std::ofstream(shipped / "game.test_own.json") << R"({"schema_version": 2, "kind": "ui_scene", "id": "game:test_own",
      "root": {"type": "control", "name": "ours"}})";
    std::ofstream(shipped / "game.test_broken.json") << "{";
    write("game.test_own.json", R"("id": "game:test_own", "root": {"type": "control", "name": "theirs"})");
    write("game.test_broken.json", R"("id": "game:test_broken", "root": {"type": "control"})");
    write("game.mine.json", R"("id": "game:mine", "root": {"type": "control"})");
    write("mine.a.json", R"("id": "mine:a", "root": {"type": "scene", "scene": "mine:z"})");
    write("mine.z.json", R"("id": "mine:z", "root": {"type": "control"})");
    write("mine.loop1.json", R"("id": "mine:loop1", "root": {"type": "scene", "scene": "mine:loop2"})");
    write("mine.loop2.json", R"("id": "mine:loop2", "root": {"type": "scene", "scene": "mine:loop1"})");
    struct Cleanup {
        fs::path root;
        ~Cleanup() {
            dc::platform::datapacks::Clear();
            LoadUiDocuments();
            std::error_code ignored;
            fs::remove_all(root, ignored);
        }
    } cleanup{root};
    dc::platform::datapacks::Load(root / "data", {});
    LoadUiDocuments();
    EXPECT_EQ(FindScene("game:mine"), nullptr);
    ASSERT_NE(FindScene("game:test_own"), nullptr);
    RecordingActions actions;
    EXPECT_NE(BuildScene(*FindScene("game:test_own"), actions)->Find<Control>("ours"), nullptr);
    EXPECT_EQ(FindScene("game:test_broken"), nullptr);
    EXPECT_NE(FindScene("game:item_icon"), nullptr) << "as shipped, with the part it names";
    EXPECT_NE(FindScene("mine:a"), nullptr);
    EXPECT_NE(FindScene("mine:z"), nullptr);
    EXPECT_EQ(FindScene("mine:loop1"), nullptr);
    EXPECT_EQ(FindScene("mine:loop2"), nullptr);
}

} // namespace
